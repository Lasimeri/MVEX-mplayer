/*
 * dec_webm_vp9.c -- 10 x 4-Core Parallel Team Asynchronous VP9 Profile 0 Decoder
 *                   + 10.4 GiB GDDR5 Rolling YUV420 Ring (3,400 Frames = 56.6s @ 60fps!)
 *                   + 512-bit MVEX YUV420->RGBA Presentation Engine.
 *
 * Physical Core Allocation on the 61-core Intel Xeon Phi 7120A:
 *   - Core  0      : Main non-blocking command / Opus-CELT audio / 60.0 FPS pacing loop
 *   - Cores 1..12  : 24-thread 512-bit MVEX presentation pool (YUV420->RGBA, FX, Scale, Viz)
 *   - Cores 13..52 : 10 independent 4-core VP9 GOP teams (40 physical cores!):
 *                    Every lookahead GOP runs BOTH 4-tile parallel decode AND
 *                    4-thread parallel vertical/horizontal loop filtering simultaneously!
 *
 * ZERO x87, ZERO host CPU decode, ZERO libc.
 */
#include "decoders.h"
#include "knc_rt.h"
#include "mvex_kernels.h"

#include "vp9.h"
#include "vp9_compressed.h"
#include "vp9_coeff.h"
#include "vp9_prob.h"
#include "vp9_keytile.h"
#include "vp9_intertile.h"
#include "vp9_loopfilter.h"

#define VP9_NUM_TEAMS      12U   /* 12 concurrent GOP teams (Cores 13..60 = all 48 remaining cores!) */
#define VP9_HELPERS_PER_TM 3U    /* 3 helpers + 1 leader = 4 cores per GOP team (48 cores total!) */
#define VP9_LOOKAHEAD_GOPS 12U   /* dynamically capped to ring capacity in mvex_vp9_init */
#define VP9_YUV_RING_SLOTS 3400U /* up to 3,400 x 3.13 MiB = ~10.39 GiB GDDR5 (~56.6s @ 60fps!) */

/* One self-contained 4-core VP9 GOP decoder context (~35 MiB in GDDR5) */
struct vp9_gop_ctx {
    struct hvr_vp9_coeff_model   coeff[4];
    struct hvr_vp9_noncoef_model noncoef[4];
    struct hvr_vp9_coeff_model   work_coeff;
    struct hvr_vp9_noncoef_model work_noncoef;
    struct hvr_vp9_coeff_model   tile_coeff[4];
    struct hvr_vp9_noncoef_model tile_noncoef[4];
    struct hvr_vp9_loop_state    loop;
    struct hvr_vp9_reference     refs[8];
    struct hvr_vp9_motion_cell  *grid_cells[2];
    uint8_t                     *ref_pool[9]; /* 9 x YUV420 64px-padded ref frames */
    int                          slots[8];
    int                          grid_idx;
    int                          last_key;
    int                          prev_show;
};

/* One slot in the 3,400-frame GDDR5 YUV420 decoded frame ring */
struct vp9_yuv_slot {
    volatile int64_t frame_tag;  /* >=0: frame index resident & ready; -1: empty */
    uint8_t         *y;
    uint8_t         *u;
    uint8_t         *v;
};

/* Private 4-thread dispatch mailbox per GOP team (ZERO cross-team contention!) */
struct vp9_team_disp {
    volatile uint32_t epoch;
    volatile uint32_t done;
    volatile uint32_t shutdown;
    uint32_t          job_kind; /* 1 = 4-tile decode, 2 = 4-slice loop filter */
    uint32_t          lf_pass;  /* 0 = vertical rows, 1 = horizontal cols */
    uint32_t          lf_total; /* total superblock rows or cols */
    volatile int32_t  rc[4];
    struct vp9_gop_ctx *gc;
    const uint8_t      *data;
    const struct hvr_vp9_frame_span *tiles;
    const struct hvr_vp9_key_header *kh;
    const struct hvr_vp9_inter_header *ih;
    uint8_t            *planes[3];
    const uint8_t      *refs[3][3];
    size_t              strides[3];
    struct hvr_vp9_motion_grid cur_grid;
    const struct hvr_vp9_motion_grid *prev_grid;
    uint32_t            is_inter;
    uint32_t            tx_mode;
    uint32_t            ref_mode;
    uint32_t            tile_count;
} __attribute__((aligned(64)));

struct vp9_helper_arg {
    uint32_t team_id;
    uint32_t helper_idx; /* 0, 1, 2 -> lane 1, 2, 3 */
};

struct vp9_engine {
    uint32_t            workers_booted;
    volatile uint32_t   workers_shutdown;
    volatile uint32_t   start_epoch;
    volatile uint32_t   stop_req;
    volatile uint32_t   active_bg;
    volatile uint32_t   playhead_frame;

    uint32_t            ready;
    struct mvex_media_ctx *media_ctx;
    uint32_t            w;
    uint32_t            h;
    uint32_t            pad_w;
    uint32_t            pad_h;
    size_t              y_bytes;
    size_t              uv_bytes;
    size_t              frame_bytes;
    uint32_t            num_slots;
    uint32_t            num_ctxs;
    uint32_t            lookahead_gops;
    struct vp9_gop_ctx *ctxs;
    struct vp9_yuv_slot *slots;
    volatile uint8_t   *gop_state;   /* 0=idle, 1=decoding, 2=decoded */
    uint32_t            num_gops;
};

static struct vp9_engine      g_vp9;
static struct vp9_team_disp   g_team_disp[VP9_NUM_TEAMS];
static uint32_t               g_team_ids[VP9_NUM_TEAMS];
static struct vp9_helper_arg  g_helper_args[VP9_NUM_TEAMS][VP9_HELPERS_PER_TM];

static void pin_thread_to_core(uint32_t phys_core) {
    uint64_t cpuset[4] = {0, 0, 0, 0};
    if (phys_core >= 61U) phys_core = 1U + (phys_core % 60U);
    uint32_t cpu_id = phys_core * 4U;
    if (cpu_id < 244U) {
        cpuset[cpu_id >> 6] = 1ULL << (cpu_id & 63U);
        knc_sys_sched_setaffinity(0, sizeof(cpuset), cpuset);
    }
}

static int vp9_free_ref_slot(const struct vp9_gop_ctx *gc) {
    for (int f = 0; f < 9; f++) {
        int used = 0;
        for (int i = 0; i < 8; i++) {
            if (gc->slots[i] == f) { used = 1; break; }
        }
        if (!used) return f;
    }
    return 0;
}

static void vp9_reset_gop_ctx(struct vp9_gop_ctx *gc) {
    for (int i = 0; i < 4; i++) {
        hvr_vp9_coeff_model_init(&gc->coeff[i]);
        hvr_vp9_noncoef_init(&gc->noncoef[i]);
    }
    hvr_vp9_loop_reset(&gc->loop);
    for (int i = 0; i < 8; i++) {
        gc->slots[i] = -1;
        gc->refs[i].width  = 0;
        gc->refs[i].height = 0;
    }
    gc->grid_idx  = 0;
    gc->last_key  = 0;
    gc->prev_show = 0;
}

static int run_team_lane(struct vp9_team_disp *d, uint32_t lane) {
    if (d->job_kind == 1U) {
        if (lane >= d->tile_count) return 0;
        unsigned x0 = (unsigned)(((g_vp9.pad_w / 64U) * lane / d->tile_count) * 64U);
        unsigned x1 = (unsigned)(((g_vp9.pad_w / 64U) * (lane + 1U) / d->tile_count) * 64U);
        if (d->is_inter) {
            struct hvr_intertile_result r;
            return hvr_vp9_intertile_model(d->data + d->tiles[lane].offset, d->tiles[lane].size,
                                           d->ih, d->tx_mode, x0, x1,
                                           d->planes, d->refs, d->strides, &r,
                                           &d->gc->tile_coeff[lane], &d->gc->tile_noncoef[lane],
                                           d->ref_mode, &d->cur_grid, d->prev_grid);
        } else {
            struct hvr_keytile_result r;
            return hvr_vp9_keytile_model(d->data + d->tiles[lane].offset, d->tiles[lane].size,
                                         d->kh, d->tx_mode, x0, x1,
                                         d->planes, d->strides, &r,
                                         &d->gc->tile_coeff[lane], &d->cur_grid);
        }
    } else if (d->job_kind == 2U) {
        uint32_t tot = d->lf_total;
        uint32_t s0  = (tot * lane) / 4U;
        uint32_t s1  = (tot * (lane + 1U)) / 4U;
        if (s0 >= s1) return 0;
        return hvr_vp9_loop_filter_slice(d->planes, d->strides, d->kh, &d->gc->loop,
                                         &d->cur_grid, d->lf_pass, s0, s1);
    }
    return 0;
}

/* Dispatch a 4-way parallel job to this team's 3 helpers + execute lane 0 on leader */
static void team_dispatch_and_join(struct vp9_team_disp *d) {
    d->rc[0] = d->rc[1] = d->rc[2] = d->rc[3] = 0;
    __atomic_store_n(&d->done, 0U, __ATOMIC_RELAXED);
    __atomic_add_fetch(&d->epoch, 1U, __ATOMIC_RELEASE);
    knc_sys_futex(&d->epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                  VP9_HELPERS_PER_TM, (const struct knc_timespec *)0);

    d->rc[0] = run_team_lane(d, 0U);

    for (;;) {
        uint32_t done = __atomic_load_n(&d->done, __ATOMIC_ACQUIRE);
        if (done >= VP9_HELPERS_PER_TM) break;
        int spins = 0;
        while (spins < 2000 && __atomic_load_n(&d->done, __ATOMIC_ACQUIRE) < VP9_HELPERS_PER_TM) {
            __asm__ volatile("nop" ::: "memory");
            spins++;
        }
        done = __atomic_load_n(&d->done, __ATOMIC_ACQUIRE);
        if (done >= VP9_HELPERS_PER_TM) break;
        knc_sys_futex(&d->done, KNC_FUTEX_WAIT | KNC_FUTEX_PRIVATE_FLAG,
                      done, (const struct knc_timespec *)0);
    }
}

/* Dedicated team helper thread (3 per team x 10 teams = 30 threads) */
static void vp9_team_helper_entry(void *arg) {
    struct vp9_helper_arg *ha = (struct vp9_helper_arg *)arg;
    uint32_t tm = ha->team_id;
    uint32_t hi = ha->helper_idx;
    pin_thread_to_core(13U + tm * 4U + 1U + hi);

    struct vp9_team_disp *d = &g_team_disp[tm];
    uint32_t seen_ep = 0;
    for (;;) {
        uint32_t ep = __atomic_load_n(&d->epoch, __ATOMIC_ACQUIRE);
        if (ep == seen_ep && !__atomic_load_n(&g_vp9.stop_req, __ATOMIC_ACQUIRE)) {
            int hspins = 0;
            while (ep == seen_ep && hspins < 4000) {
                if (__atomic_load_n(&d->shutdown, __ATOMIC_ACQUIRE)) {
                    knc_sys_exit_thread(0);
                }
                __asm__ volatile("nop" ::: "memory");
                ep = __atomic_load_n(&d->epoch, __ATOMIC_ACQUIRE);
                hspins++;
            }
        }
        while (ep == seen_ep) {
            if (__atomic_load_n(&d->shutdown, __ATOMIC_ACQUIRE)) {
                knc_sys_exit_thread(0);
            }
            knc_sys_futex(&d->epoch, KNC_FUTEX_WAIT | KNC_FUTEX_PRIVATE_FLAG,
                          seen_ep, (const struct knc_timespec *)0);
            ep = __atomic_load_n(&d->epoch, __ATOMIC_ACQUIRE);
        }
        seen_ep = ep;
        if (__atomic_load_n(&d->shutdown, __ATOMIC_ACQUIRE)) {
            knc_sys_exit_thread(0);
        }

        uint32_t lane = hi + 1U;
        d->rc[lane] = run_team_lane(d, lane);

        uint32_t done = __atomic_add_fetch(&d->done, 1U, __ATOMIC_RELEASE);
        if (done >= VP9_HELPERS_PER_TM) {
            knc_sys_futex(&d->done, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                          1U, (const struct knc_timespec *)0);
        }
    }
}

/* Decode one raw VP9 subframe using all 4 cores of team `tm` (4-tile + 4-slice loop filter!) */
static int vp9_decode_subframe_team(uint32_t tm, struct vp9_gop_ctx *gc,
                                    const uint8_t *data, size_t size,
                                    int *out_visible_ref_slot) {
    *out_visible_ref_slot = -1;
    struct hvr_vp9_prefix pfx;
    if (hvr_vp9_prefix(data, size, &pfx) != 0) return -1;
    if (pfx.show_existing) {
        int s = gc->slots[pfx.reference_index & 7U];
        if (s >= 0) *out_visible_ref_slot = s;
        return 0;
    }

    struct hvr_vp9_key_header kh;
    struct hvr_vp9_inter_header ih;
    struct hvr_vp9_frame_span tiles[64];
    size_t tile_count = 0;
    unsigned tx_mode = 0, ref_mode = 0;

    if (pfx.is_inter) {
        if (hvr_vp9_read_inter_header(data, size, gc->refs, &ih) != 0) return -1;
        kh = ih.common;
        if (hvr_vp9_inter_no_updates(data + kh.compressed_header_offset, kh.compressed_header_bytes,
                                     0, (int)ih.filter_switchable, (int)ih.high_precision_mv,
                                     (ih.sign_bias[1] != ih.sign_bias[0] || ih.sign_bias[2] != ih.sign_bias[0]),
                                     &tx_mode, &ref_mode) != 0) {
            return -1;
        }
        if (hvr_vp9_key_tiles(data, size, &kh, tiles, 64, &tile_count) != 0) return -1;
    } else {
        vp9_reset_gop_ctx(gc);
        if (hvr_vp9_read_key_header(data, size, &kh) != 0) return -1;
        if (hvr_vp9_key_no_updates(data + kh.compressed_header_offset, kh.compressed_header_bytes,
                                   0, &tx_mode) != 0) {
            return -1;
        }
        if (hvr_vp9_key_tiles(data, size, &kh, tiles, 64, &tile_count) != 0) return -1;
    }

    if (tile_count == 0 || tile_count != kh.tile_cols || kh.tile_rows != 1) return -1;

    int fslot = vp9_free_ref_slot(gc);
    uint8_t *base = gc->ref_pool[fslot];
    uint8_t *planes[3] = { base, base + g_vp9.y_bytes, base + g_vp9.y_bytes + g_vp9.uv_bytes };
    size_t strides[3]  = { g_vp9.pad_w, g_vp9.pad_w / 2U, g_vp9.pad_w / 2U };

    unsigned ctx_i = kh.context_index & 3U;
    gc->work_coeff   = gc->coeff[ctx_i];
    gc->work_noncoef = gc->noncoef[ctx_i];
    hvr_vp9_coeff_model_clear_counts(&gc->work_coeff);
    hvr_vp9_noncoef_clear_counts(&gc->work_noncoef);
    hvr_vp9_loop_update(&gc->loop, &kh);

    gc->grid_idx ^= 1;
    unsigned mw = (g_vp9.w + 7U) / 8U;
    unsigned mh = (g_vp9.h + 7U) / 8U;
    struct hvr_vp9_motion_grid cur_grid  = { gc->grid_cells[gc->grid_idx], mw, mh };
    struct hvr_vp9_motion_grid prev_grid = { gc->grid_cells[gc->grid_idx ^ 1], mw, mh };
    knc_memzero(cur_grid.cells, (size_t)mw * mh * sizeof(struct hvr_vp9_motion_cell));

    const uint8_t *refs[3][3];
    if (pfx.is_inter) {
        for (int q = 0; q < 3; q++) {
            int rs = gc->slots[ih.ref_index[q] & 7U];
            if (rs < 0) return -1;
            uint8_t *rb = gc->ref_pool[rs];
            refs[q][0] = rb;
            refs[q][1] = rb + g_vp9.y_bytes;
            refs[q][2] = rb + g_vp9.y_bytes + g_vp9.uv_bytes;
        }
    }

    const struct hvr_vp9_motion_grid *pm =
        (gc->prev_show && !kh.frame.error_resilient) ? &prev_grid : (const struct hvr_vp9_motion_grid *)0;

    struct vp9_team_disp *d = &g_team_disp[tm];
    d->gc        = gc;
    d->data      = data;
    d->tiles     = tiles;
    d->kh        = &kh;
    d->ih        = &ih;
    for (int p = 0; p < 3; p++) {
        d->planes[p]  = planes[p];
        d->strides[p] = strides[p];
        for (int q = 0; q < 3; q++) d->refs[q][p] = pfx.is_inter ? refs[q][p] : (const uint8_t *)0;
    }
    d->cur_grid   = cur_grid;
    d->prev_grid  = pm;
    d->is_inter   = (uint32_t)pfx.is_inter;
    d->tx_mode    = tx_mode;
    d->ref_mode   = ref_mode;
    d->tile_count = (uint32_t)tile_count;

    /* Stage 1: 4-Core Parallel VP9 Tile Decode */
    if (tile_count >= 2 && tile_count <= 4) {
        for (size_t t = 0; t < tile_count; t++) {
            gc->tile_coeff[t] = gc->work_coeff;
            if (pfx.is_inter) gc->tile_noncoef[t] = gc->work_noncoef;
        }
        d->job_kind = 1U;
        team_dispatch_and_join(d);
        for (size_t t = 0; t < tile_count; t++) {
            if (d->rc[t] != 0) return -1;
        }
        gc->work_coeff = gc->tile_coeff[0];
        if (pfx.is_inter) gc->work_noncoef = gc->tile_noncoef[0];
        for (size_t t = 1; t < tile_count; t++) {
            hvr_vp9_coeff_model_merge_counts(&gc->work_coeff, &gc->tile_coeff[t]);
            if (pfx.is_inter) hvr_vp9_noncoef_merge_counts(&gc->work_noncoef, &gc->tile_noncoef[t]);
        }
    } else {
        for (size_t t = 0; t < tile_count; t++) {
            unsigned x0 = (unsigned)(((g_vp9.pad_w / 64U) * t / tile_count) * 64U);
            unsigned x1 = (unsigned)(((g_vp9.pad_w / 64U) * (t + 1U) / tile_count) * 64U);
            if (pfx.is_inter) {
                struct hvr_intertile_result r;
                if (hvr_vp9_intertile_model(data + tiles[t].offset, tiles[t].size, &ih,
                                            tx_mode, x0, x1, planes, refs, strides, &r,
                                            &gc->work_coeff, &gc->work_noncoef, ref_mode,
                                            &cur_grid, pm) != 0) return -1;
            } else {
                struct hvr_keytile_result r;
                if (hvr_vp9_keytile_model(data + tiles[t].offset, tiles[t].size, &kh,
                                          tx_mode, x0, x1, planes, strides, &r,
                                          &gc->work_coeff, &cur_grid) != 0) return -1;
            }
        }
    }

    /* Stage 2: 4-Core Parallel Vertical & Horizontal VP9 Loop Filter! */
    if (kh.loop_filter_level > 0) {
        d->job_kind = 2U;
        d->lf_pass  = 0U;
        d->lf_total = (mh + 7U) / 8U; /* superblock rows */
        team_dispatch_and_join(d);

        d->lf_pass  = 1U;
        d->lf_total = (mw + 7U) / 8U; /* superblock cols */
        team_dispatch_and_join(d);
    }

    if (!kh.frame.error_resilient && !kh.parallel_mode) {
        hvr_vp9_coeff_model_adapt(&gc->work_coeff, pfx.is_inter && gc->last_key);
        if (pfx.is_inter) hvr_vp9_noncoef_adapt(&gc->work_noncoef, ih.high_precision_mv);
    }
    if (kh.refresh_context) {
        gc->coeff[ctx_i] = gc->work_coeff;
        if (pfx.is_inter) gc->noncoef[ctx_i] = gc->work_noncoef;
    }

    unsigned refresh = pfx.is_inter ? ih.refresh_flags : 255U;
    for (int i = 0; i < 8; i++) {
        if (refresh & (1U << i)) {
            gc->slots[i]        = fslot;
            gc->refs[i].width   = g_vp9.w;
            gc->refs[i].height  = g_vp9.h;
        }
    }
    gc->last_key  = !pfx.is_inter;
    gc->prev_show = (int)pfx.show_frame;
    if (pfx.show_frame) *out_visible_ref_slot = fslot;
    return 0;
}

static uint32_t find_gop_for_frame(const struct mvex_media_ctx *ctx, uint32_t frame_idx) {
    for (uint32_t g = 0; g < ctx->num_gops; g++) {
        if (frame_idx >= ctx->gops[g].start_frame && frame_idx < ctx->gops[g].end_frame) {
            return g;
        }
    }
    return 0;
}

/* Decode an entire VP9 GOP asynchronously using all 4 cores of team `tm` */
static void vp9_team_decode_gop(struct mvex_media_ctx *ctx, uint32_t tm, uint32_t gop_id) {
    struct vp9_gop_ctx *gc = &g_vp9.ctxs[tm];
    uint32_t start = ctx->gops[gop_id].start_frame;
    uint32_t end   = ctx->gops[gop_id].end_frame;

    vp9_reset_gop_ctx(gc);

    for (uint32_t f = start; f < end; f++) {
        if (__atomic_load_n(&g_vp9.stop_req, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&g_vp9.gop_state[gop_id], 0U, __ATOMIC_RELEASE);
            return;
        }

        uint32_t ph = __atomic_load_n(&g_vp9.playhead_frame, __ATOMIC_ACQUIRE);
        uint32_t ph_gop = find_gop_for_frame(ctx, ph);
        if (gop_id + 1U < ph_gop || gop_id >= ph_gop + g_vp9.lookahead_gops) {
            __atomic_store_n(&g_vp9.gop_state[gop_id], 0U, __ATOMIC_RELEASE);
            return;
        }

        /* Ring protection: never overwrite frames still ahead of playhead! */
        uint32_t ring_margin = (g_vp9.num_slots > 256U) ? 64U : (g_vp9.num_slots / 4U);
        while (!__atomic_load_n(&g_vp9.stop_req, __ATOMIC_ACQUIRE)) {
            uint32_t cur_ph = __atomic_load_n(&g_vp9.playhead_frame, __ATOMIC_ACQUIRE);
            if (f < cur_ph + g_vp9.num_slots - ring_margin) break;
            knc_sleep_us(2000);
        }
        if (__atomic_load_n(&g_vp9.stop_req, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&g_vp9.gop_state[gop_id], 0U, __ATOMIC_RELEASE);
            return;
        }

        const struct mvex_chunk_ref *ref = &ctx->vframes[f];
        const uint8_t *pkt = ctx->file_data + ref->offset;
        struct hvr_vp9_superframe sf;
        int vis_slot = -1;

        if (hvr_vp9_split(pkt, ref->size, &sf) == 0 && sf.count > 0) {
            for (unsigned k = 0; k < sf.count; k++) {
                int s = -1;
                if (vp9_decode_subframe_team(tm, gc, pkt + sf.frames[k].offset,
                                             sf.frames[k].size, &s) != 0) {
                    __atomic_store_n(&g_vp9.gop_state[gop_id], 0U, __ATOMIC_RELEASE);
                    return;
                }
                if (s >= 0) vis_slot = s;
            }
        } else {
            if (vp9_decode_subframe_team(tm, gc, pkt, ref->size, &vis_slot) != 0) {
                __atomic_store_n(&g_vp9.gop_state[gop_id], 0U, __ATOMIC_RELEASE);
                return;
            }
        }

        if (vis_slot >= 0) {
            uint32_t rslot = f % g_vp9.num_slots;
            mvex_memcpy_aligned(g_vp9.slots[rslot].y, gc->ref_pool[vis_slot], g_vp9.frame_bytes);
            __atomic_store_n(&g_vp9.slots[rslot].frame_tag, (int64_t)f, __ATOMIC_RELEASE);
        }
    }

    __atomic_store_n(&g_vp9.gop_state[gop_id], 2U, __ATOMIC_RELEASE);
}

/* Persistent VP9 GOP Team Leader (10 leaders on cores 13, 17, 21, ..., 49) */
static void vp9_team_leader_entry(void *arg) {
    uint32_t tm = *(uint32_t *)arg;
    pin_thread_to_core(13U + tm * 4U);

    uint32_t seen_ep = 0;
    for (;;) {
        uint32_t ep = __atomic_load_n(&g_vp9.start_epoch, __ATOMIC_ACQUIRE);
        while (ep == seen_ep) {
            if (__atomic_load_n(&g_vp9.workers_shutdown, __ATOMIC_ACQUIRE)) {
                knc_sys_exit_thread(0);
            }
            knc_sys_futex(&g_vp9.start_epoch, KNC_FUTEX_WAIT | KNC_FUTEX_PRIVATE_FLAG,
                          seen_ep, (const struct knc_timespec *)0);
            ep = __atomic_load_n(&g_vp9.start_epoch, __ATOMIC_ACQUIRE);
        }
        seen_ep = ep;
        if (__atomic_load_n(&g_vp9.workers_shutdown, __ATOMIC_ACQUIRE)) {
            knc_sys_exit_thread(0);
        }

        __atomic_add_fetch(&g_vp9.active_bg, 1U, __ATOMIC_ACQ_REL);
        struct mvex_media_ctx *ctx = g_vp9.media_ctx;

        while (!__atomic_load_n(&g_vp9.stop_req, __ATOMIC_ACQUIRE) &&
               tm < g_vp9.num_ctxs && ctx && g_vp9.ready) {
            uint32_t ph     = __atomic_load_n(&g_vp9.playhead_frame, __ATOMIC_ACQUIRE);
            uint32_t ph_gop = find_gop_for_frame(ctx, ph);
            uint32_t g_end  = ph_gop + g_vp9.lookahead_gops;
            if (g_end > ctx->num_gops) g_end = ctx->num_gops;

            int32_t claimed = -1;
            for (uint32_t g = ph_gop; g < g_end; g++) {
                uint8_t st = __atomic_load_n(&g_vp9.gop_state[g], __ATOMIC_ACQUIRE);
                if (st == 2U) {
                    uint32_t sf = ctx->gops[g].start_frame;
                    if (__atomic_load_n(&g_vp9.slots[sf % g_vp9.num_slots].frame_tag, __ATOMIC_ACQUIRE) != (int64_t)sf) {
                        uint8_t exp2 = 2U;
                        __atomic_compare_exchange_n(&g_vp9.gop_state[g], &exp2, 0U,
                                                    0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
                    }
                }
                uint8_t expected = 0U;
                if (__atomic_compare_exchange_n(&g_vp9.gop_state[g], &expected, 1U,
                                                0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
                    claimed = (int32_t)g;
                    break;
                }
            }

            if (claimed >= 0) {
                vp9_team_decode_gop(ctx, tm, (uint32_t)claimed);
            } else {
                knc_sleep_us(4000);
            }
        }

        uint32_t rem = __atomic_sub_fetch(&g_vp9.active_bg, 1U, __ATOMIC_ACQ_REL);
        if (rem == 0U) {
            knc_sys_futex(&g_vp9.active_bg, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                          1U, (const struct knc_timespec *)0);
        }
    }
}

void mvex_vp9_boot_workers(void) {
    if (g_vp9.workers_booted) return;
    knc_memzero(&g_vp9, sizeof(g_vp9));
    knc_memzero(g_team_disp, sizeof(g_team_disp));
    g_vp9.stop_req = 1U;

    const size_t stack_sz = 256U * 1024U;
    for (uint32_t tm = 0; tm < VP9_NUM_TEAMS; tm++) {
        for (uint32_t hi = 0; hi < VP9_HELPERS_PER_TM; hi++) {
            uint8_t *stk = (uint8_t *)knc_vram_alloc_perm(stack_sz);
            if (!stk) return;
            g_helper_args[tm][hi].team_id    = tm;
            g_helper_args[tm][hi].helper_idx = hi;
            knc_sys_clone_thread(vp9_team_helper_entry, stk + stack_sz, &g_helper_args[tm][hi]);
        }
        uint8_t *lstk = (uint8_t *)knc_vram_alloc_perm(stack_sz);
        if (!lstk) return;
        g_team_ids[tm] = tm;
        knc_sys_clone_thread(vp9_team_leader_entry, lstk + stack_sz, &g_team_ids[tm]);
    }
    g_vp9.workers_booted = 1U;
}

void mvex_vp9_shutdown_workers(void) {
    if (!g_vp9.workers_booted) return;
    mvex_vp9_stop();
    __atomic_store_n(&g_vp9.workers_shutdown, 1U, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_vp9.start_epoch, 1U, __ATOMIC_RELEASE);
    knc_sys_futex(&g_vp9.start_epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                  VP9_NUM_TEAMS, (const struct knc_timespec *)0);

    for (uint32_t tm = 0; tm < VP9_NUM_TEAMS; tm++) {
        __atomic_store_n(&g_team_disp[tm].shutdown, 1U, __ATOMIC_RELEASE);
        __atomic_add_fetch(&g_team_disp[tm].epoch, 1U, __ATOMIC_RELEASE);
        knc_sys_futex(&g_team_disp[tm].epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                      VP9_HELPERS_PER_TM, (const struct knc_timespec *)0);
    }
    knc_sleep_us(30000);
}

void mvex_vp9_stop(void) {
    if (!g_vp9.workers_booted) return;
    __atomic_store_n(&g_vp9.stop_req, 1U, __ATOMIC_RELEASE);
    for (;;) {
        uint32_t act = __atomic_load_n(&g_vp9.active_bg, __ATOMIC_ACQUIRE);
        if (act == 0U) break;
        knc_sleep_us(2000);
    }
    g_vp9.ready     = 0U;
    g_vp9.media_ctx = (struct mvex_media_ctx *)0;
}

int mvex_vp9_init(struct mvex_media_ctx *ctx) {
    mvex_vp9_stop();
    if (!ctx->has_video || ctx->fmt != MVEX_FMT_WEBM) return -1;

    uint32_t pw = (ctx->src_w + 63U) & ~63U;
    uint32_t ph = (ctx->src_h + 63U) & ~63U;
    size_t y_b  = (size_t)pw * ph;
    size_t uv_b = (size_t)(pw / 2U) * (ph / 2U);
    size_t fb   = ((y_b + 2U * uv_b) + 127U) & ~(size_t)63U; /* +64B tail safety for KNC vloadunpackhd */

    g_vp9.media_ctx   = ctx;
    g_vp9.w           = ctx->src_w;
    g_vp9.h           = ctx->src_h;
    g_vp9.pad_w       = pw;
    g_vp9.pad_h       = ph;
    g_vp9.y_bytes     = y_b;
    g_vp9.uv_bytes    = uv_b;
    g_vp9.frame_bytes = fb;
    g_vp9.num_gops    = ctx->num_gops;
    __atomic_store_n(&g_vp9.playhead_frame, 0U, __ATOMIC_RELEASE);

    unsigned mw = (ctx->src_w + 7U) / 8U;
    unsigned mh = (ctx->src_h + 7U) / 8U;
    size_t grid_bytes = (size_t)mw * mh * sizeof(struct hvr_vp9_motion_cell);
    uint64_t ctx_bytes = (uint64_t)sizeof(struct vp9_gop_ctx) + 2ULL * (uint64_t)grid_bytes + 9ULL * (uint64_t)fb;

    /* Probe live free normal-page GDDR5 via SYS_sysinfo AND strictly enforce <= 4 GiB VRAM ceiling */
    uint64_t free_ram    = knc_free_gddr5_bytes();
    uint64_t used_vram   = knc_vram_used_bytes();
    uint64_t cap_vram    = MVEX_VRAM_BUDGET_BYTES - (128ULL << 20); /* reserve 128 MiB for post-init buffers */
    uint64_t budget_rem  = (used_vram < cap_vram) ? (cap_vram - used_vram) : 0ULL;
    uint64_t os_headroom = 384ULL << 20;
    uint64_t free_rem    = (free_ram > os_headroom) ? (free_ram - os_headroom) : (96ULL << 20);
    uint64_t avail_total = (free_ram > 0ULL && free_rem < budget_rem) ? free_rem : budget_rem;

    uint32_t nctx = VP9_NUM_TEAMS;
    if (nctx > ctx->num_gops) nctx = ctx->num_gops;
    /* Keep team reference pools <= 25% of available GDDR5 so ring retains ample lookahead */
    if (ctx_bytes > 0ULL) {
        uint64_t max_ctx_mem = avail_total / 4ULL;
        uint32_t max_ctx = (uint32_t)(max_ctx_mem / ctx_bytes);
        if (max_ctx < 2U) max_ctx = 2U;
        if (nctx > max_ctx) nctx = max_ctx;
    }
    if (nctx == 0U) nctx = 1U;
    g_vp9.num_ctxs  = nctx;
    g_vp9.ctxs      = (struct vp9_gop_ctx *)knc_vram_alloc_media((size_t)nctx * sizeof(struct vp9_gop_ctx));
    g_vp9.gop_state = (volatile uint8_t *)knc_vram_alloc_media((size_t)ctx->num_gops + 64U);
    if (!g_vp9.ctxs || !g_vp9.gop_state) return -1;
    knc_memzero((void *)g_vp9.gop_state, (size_t)ctx->num_gops + 64U);

    for (uint32_t c = 0; c < nctx; c++) {
        knc_memzero(&g_vp9.ctxs[c], sizeof(struct vp9_gop_ctx));
        g_vp9.ctxs[c].grid_cells[0] = (struct hvr_vp9_motion_cell *)knc_vram_alloc_media(grid_bytes);
        g_vp9.ctxs[c].grid_cells[1] = (struct hvr_vp9_motion_cell *)knc_vram_alloc_media(grid_bytes);
        if (!g_vp9.ctxs[c].grid_cells[0] || !g_vp9.ctxs[c].grid_cells[1]) return -1;
        for (int r = 0; r < 9; r++) {
            g_vp9.ctxs[c].ref_pool[r] = (uint8_t *)knc_vram_alloc_media(fb);
            if (!g_vp9.ctxs[c].ref_pool[r]) return -1;
        }
    }

    /* Allocate GDDR5 rolling YUV420 decoded frame ring dynamically within live free GDDR5 */
    uint64_t spent_ctx = (uint64_t)nctx * ctx_bytes + (uint64_t)ctx->num_gops + 4096ULL;
    uint64_t ring_budget = (avail_total > spent_ctx) ? (avail_total - spent_ctx) : (64ULL * (uint64_t)fb);
    uint32_t nslots = VP9_YUV_RING_SLOTS;
    if (nslots > ctx->num_vframes) nslots = ctx->num_vframes;
    uint64_t max_s = ring_budget / (uint64_t)(fb + sizeof(struct vp9_yuv_slot));
    if (nslots > max_s) nslots = (uint32_t)max_s;
    if (nslots < 64U) nslots = 64U;

    uint32_t avg_gop = (ctx->num_gops > 0U) ? ((ctx->num_vframes + ctx->num_gops - 1U) / ctx->num_gops) : 300U;
    if (avg_gop < 32U) avg_gop = 32U;
    uint32_t la = (nslots + avg_gop - 1U) / avg_gop + 1U;
    if (la < 2U) la = 2U;
    if (la > nctx) la = nctx;
    g_vp9.lookahead_gops = la;

    knc_log_str("[MVEX-VP9] free_gddr5_mib="); knc_log_u64(free_ram >> 20);
    knc_log_str(" teams="); knc_log_u64(nctx);
    knc_log_str(" ring_slots="); knc_log_u64(nslots);
    knc_log_str(" ring_mib="); knc_log_u64(((uint64_t)nslots * (uint64_t)fb) >> 20);
    knc_log_str(" lookahead_gops="); knc_log_u64(la);
    knc_log_nl();

    g_vp9.num_slots = nslots;
    g_vp9.slots = (struct vp9_yuv_slot *)knc_vram_alloc_media((size_t)nslots * sizeof(struct vp9_yuv_slot));
    uint8_t *slab = (uint8_t *)knc_vram_alloc_media((size_t)nslots * fb);
    if (!g_vp9.slots || !slab) return -1;

    for (uint32_t s = 0; s < nslots; s++) {
        g_vp9.slots[s].frame_tag = -1;
        uint8_t *base = slab + (size_t)s * fb;
        g_vp9.slots[s].y = base;
        g_vp9.slots[s].u = base + y_b;
        g_vp9.slots[s].v = base + y_b + uv_b;
    }

    g_vp9.ready = 1U;
    return 0;
}

void mvex_vp9_start(struct mvex_media_ctx *ctx) {
    if (!g_vp9.ready || !g_vp9.workers_booted) return;
    g_vp9.media_ctx = ctx;
    __atomic_store_n(&g_vp9.stop_req, 0U, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_vp9.start_epoch, 1U, __ATOMIC_RELEASE);
    knc_sys_futex(&g_vp9.start_epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                  VP9_NUM_TEAMS, (const struct knc_timespec *)0);
}

void mvex_vp9_set_playhead(struct mvex_media_ctx *ctx, uint32_t frame_idx) {
    (void)ctx;
    if (!g_vp9.ready) return;
    __atomic_store_n(&g_vp9.playhead_frame, frame_idx, __ATOMIC_RELEASE);
}

int mvex_vp9_wait_frame(uint32_t frame_idx, uint64_t timeout_us) {
    if (!g_vp9.ready || g_vp9.num_slots == 0) return -1;
    uint32_t rslot = frame_idx % g_vp9.num_slots;
    uint64_t t0 = knc_now_us();
    while (knc_now_us() - t0 < timeout_us) {
        if (__atomic_load_n(&g_vp9.slots[rslot].frame_tag, __ATOMIC_ACQUIRE) == (int64_t)frame_idx) {
            return 0;
        }
        knc_sleep_us(2000);
    }
    return -1;
}

int mvex_vp9_is_ready(uint32_t frame_idx) {
    if (!g_vp9.ready || g_vp9.num_slots == 0) return 0;
    uint32_t rslot = frame_idx % g_vp9.num_slots;
    return __atomic_load_n(&g_vp9.slots[rslot].frame_tag, __ATOMIC_ACQUIRE) == (int64_t)frame_idx;
}

uint32_t mvex_vp9_contiguous_ready(uint32_t from_frame, uint32_t max_check) {
    if (!g_vp9.ready || g_vp9.num_slots == 0 || !g_vp9.media_ctx) return 0;
    uint32_t tot = g_vp9.media_ctx->num_vframes;
    uint32_t n = 0;
    while (n < max_check && (from_frame + n) < tot) {
        uint32_t f = from_frame + n;
        if (__atomic_load_n(&g_vp9.slots[f % g_vp9.num_slots].frame_tag, __ATOMIC_ACQUIRE) != (int64_t)f) {
            break;
        }
        n++;
    }
    return n;
}

/* Parallel 512-bit MVEX 2D bilinear [3/4, 1/4] YUV420 -> RGBA8888 conversion worker */
struct vp9_rgba_job {
    const uint8_t *y;
    const uint8_t *u;
    const uint8_t *v;
    uint32_t      *dst;
    uint32_t       y_stride;
    uint32_t       uv_stride;
    uint32_t       chroma_h;
    uint32_t       dst_stride_px;
    uint32_t       w32;
    const struct mvex_video_fx_vec *fx;
};

static void vp9_yuv420_rgba_worker(uint32_t tid, uint32_t y0, uint32_t y1, void *arg) {
    (void)tid;
    struct vp9_rgba_job *j = (struct vp9_rgba_job *)arg;
    uint32_t ch = j->chroma_h;
    for (uint32_t row = y0; row < y1; row++) {
        uint32_t r0 = row >> 1;
        uint32_t r1;
        if ((row & 1U) == 0U) {
            r1 = (r0 > 0U) ? (r0 - 1U) : 0U;
        } else {
            r1 = (r0 + 1U < ch) ? (r0 + 1U) : (ch - 1U);
        }
        mvex_yuv420_row_to_rgba_bilinear(
            j->y + (size_t)row * j->y_stride,
            j->u + (size_t)r0  * j->uv_stride,
            j->u + (size_t)r1  * j->uv_stride,
            j->v + (size_t)r0  * j->uv_stride,
            j->v + (size_t)r1  * j->uv_stride,
            j->dst + (size_t)row * j->dst_stride_px,
            j->w32, j->fx);
    }
}

/* Non-blocking presentation: converts ready GDDR5 YUV420 frame -> RGBA8888 via 512-bit MVEX! */
int mvex_vp9_get_rgba(struct mvex_media_ctx *ctx, uint32_t frame_idx,
                      const struct mvex_video_fx_vec *fx, uint64_t *out_mvex_ops,
                      uint32_t *out_actual_frame) {
    if (!g_vp9.ready || frame_idx >= ctx->num_vframes) return -1;

    uint32_t chosen = frame_idx;
    uint32_t rslot  = chosen % g_vp9.num_slots;
    if (__atomic_load_n(&g_vp9.slots[rslot].frame_tag, __ATOMIC_ACQUIRE) != (int64_t)chosen) {
        uint32_t g = find_gop_for_frame(ctx, frame_idx);
        uint32_t gstart = ctx->gops[g].start_frame;
        int found = 0;
        for (uint32_t f = frame_idx; f > gstart; f--) {
            uint32_t cand = f - 1U;
            uint32_t cs = cand % g_vp9.num_slots;
            if (__atomic_load_n(&g_vp9.slots[cs].frame_tag, __ATOMIC_ACQUIRE) == (int64_t)cand) {
                chosen = cand;
                rslot  = cs;
                found  = 1;
                break;
            }
        }
        if (!found) return 1;
    }

    if (out_actual_frame) *out_actual_frame = chosen;

    struct vp9_rgba_job rj;
    rj.y             = g_vp9.slots[rslot].y;
    rj.u             = g_vp9.slots[rslot].u;
    rj.v             = g_vp9.slots[rslot].v;
    rj.dst           = ctx->rgba_native;
    rj.y_stride      = g_vp9.pad_w;
    rj.uv_stride     = g_vp9.pad_w / 2U;
    rj.chroma_h      = (ctx->src_h + 1U) >> 1;
    rj.dst_stride_px = ctx->pad_w;
    rj.w32           = (ctx->src_w + 31U) & ~31U;
    if (rj.w32 > ctx->pad_w) rj.w32 = ctx->pad_w;
    rj.fx            = fx;
    knc_pool_parallel_for(ctx->src_h, 8U, vp9_yuv420_rgba_worker, &rj);

    if (out_mvex_ops) {
        uint64_t vecs = (uint64_t)(rj.w32 >> 4) * ctx->src_h;
        *out_mvex_ops += vecs * (fx->do_gamma ? 68ULL : 50ULL);
    }
    return 0;
}

uint32_t mvex_vp9_cached_frames(void) {
    if (!g_vp9.ready) return 0;
    uint32_t c = 0;
    for (uint32_t i = 0; i < g_vp9.num_slots; i++) {
        if (__atomic_load_n(&g_vp9.slots[i].frame_tag, __ATOMIC_RELAXED) >= 0) c++;
    }
    return c;
}

uint32_t mvex_vp9_ring_slots(void) {
    return g_vp9.ready ? g_vp9.num_slots : 0U;
}
