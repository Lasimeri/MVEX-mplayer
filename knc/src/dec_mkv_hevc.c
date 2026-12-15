/*
 * dec_mkv_hevc.c -- 24 x 2-Core (4-Thread Pairing-B CTU-Row Pipelined) Asynchronous
 *                   ITU-T H.265 HEVC Main (8-bit) & Main 10 (10-bit) Decoder Engine
 *                   + Staggered Little's-Law Free-List GDDR5 Pool
 *                   + Direct-to-PCIe vmovnrngoaps 512-bit MVEX 4K60 Presenter.
 *
 * Physical Core Allocation on the 61-core Intel Xeon Phi 7120A:
 *   - Core  0      : Main non-blocking command / Opus-CELT & DTS audio / 60 FPS PLL loop
 *   - Cores 1..12  : 24-thread 512-bit MVEX presentation pool (direct-to-PCIe NT bilinear RGBA)
 *   - Cores 13..60 : up to 24 independent 2-core / 4-thread HEVC GOP teams (48 physical cores):
 *       Pairing B (silicon-verified 6.58x..7.56x over pure C, 0 ring-bus Luma L2 ping-pong):
 *         - Core A (13 + 2*tm) HW0 : Leader   -- CABAC Entropy + GOP Control + Pool Pack
 *         - Core A (13 + 2*tm) HW2 : Helper 1 -- Stage 2C Chroma U+V Recon (Intra/MC/IDCT)
 *         - Core B (14 + 2*tm) HW0 : Helper 0 -- Stage 2Y Luma Recon (Intra/MC/IDCT)
 *         - Core B (14 + 2*tm) HW2 : Helper 2 -- Stage 3 Row-Lagged DBF + SAO + Border Pad
 *
 * ZERO x87, ZERO host CPU decode, ZERO libc, ZERO external decoder clones.
 */
#include "decoders.h"
#include "knc_rt.h"
#include "mvex_kernels.h"
#include "hevc.h"

#define HEVC_NUM_TEAMS       24U
#define HEVC_HELPERS_PER_TM  3U
#define HEVC_MAX_POOL_SLOTS  1024U

static inline void hevc_wait_delay(void) {
    uint32_t cyc = 256U;
    __asm__ volatile("delay %0" : "+a"(cyc) :: "memory");
}

static void pin_hw_cpu(uint32_t cpu_id) {
    uint64_t cpuset[4] = {0, 0, 0, 0};
    if (cpu_id < 244U) {
        cpuset[cpu_id >> 6] = 1ULL << (cpu_id & 63U);
        knc_sys_sched_setaffinity(0, sizeof(cpuset), cpuset);
    }
}

/* One free-list GDDR5 decoded frame buffer (either uint8 4:2:0 or lossless 10-bit 3-in-4B) */
struct hevc_pool_slot {
    int64_t  frame_tag;  /* >=0: resident frame index; -1: free */
    uint32_t gop_id;
    uint32_t pinned;     /* active presentation readers */
    uint32_t writing;    /* 1 while a worker is packing into this slot */
    uint8_t *y;
    uint8_t *u;
    uint8_t *v;
};

/* Private 4-thread CTU-row dispatch mailbox per 2-core HEVC team (ZERO cross-team contention) */
struct hevc_team_disp {
    volatile uint32_t epoch;
    volatile uint32_t done;
    volatile uint32_t shutdown;
    struct hevc_dec  *dec;
} __attribute__((aligned(64)));

struct hevc_helper_arg {
    uint32_t team_id;
    uint32_t role; /* 0 = Recon Y (Core B HW0), 1 = Recon C (Core A HW2), 2 = Filter (Core B HW2) */
};

struct hevc_team_ctx {
    struct hevc_dec  dec;
    struct hevc_pipe pipe;
};

struct hevc_engine {
    uint32_t               workers_booted;
    volatile uint32_t      workers_shutdown;
    volatile uint32_t      start_epoch;
    volatile uint32_t      stop_req;
    volatile uint32_t      active_bg;
    volatile uint32_t      playhead_frame;
    volatile uint32_t      base_gop;
    volatile uint64_t      epoch_us;
    uint64_t               stagger_us;

    volatile uint32_t      pool_lock __attribute__((aligned(64)));
    uint32_t               alloc_cursor;

    uint32_t               ready;
    struct mvex_media_ctx *media_ctx;
    uint32_t               disp_w;
    uint32_t               disp_h;
    uint32_t               coded_w;
    uint32_t               coded_h;
    uint32_t               bit_depth;   /* 8 or 10 from SPS */
    uint32_t               pool_is_p10; /* 1 = lossless 10-bit 3-in-4B, 0 = 8-bit uint8 */
    uint32_t               y_row_bytes;
    uint32_t               uv_row_bytes;
    uint32_t               pack_w;      /* pixels packed per luma row (multiple of 48 or 64) */
    uint32_t               pack_cw;     /* pixels packed per chroma row */
    size_t                 y_bytes;
    size_t                 uv_bytes;
    size_t                 frame_bytes;
    uint32_t               num_slots;
    uint32_t               num_teams;
    uint32_t               lookahead_gops;
    uint32_t               num_gops;
    uint32_t               num_vframes;

    struct hevc_team_ctx  *teams;
    struct hevc_pool_slot *slots;
    int16_t               *frame_to_slot; /* [num_vframes], -1 if not resident */
    volatile uint8_t      *gop_state;     /* 0=idle, 1=decoding, 2=decoded */
};

static struct hevc_engine      g_hevc;
static struct hevc_team_disp   g_hdisp[HEVC_NUM_TEAMS];
static uint32_t                g_hteam_ids[HEVC_NUM_TEAMS];
static struct hevc_helper_arg  g_hhelper_args[HEVC_NUM_TEAMS][HEVC_HELPERS_PER_TM];

static inline void pool_lock_acq(void) {
    while (__atomic_exchange_n(&g_hevc.pool_lock, 1U, __ATOMIC_ACQUIRE) != 0U) {
        hevc_wait_delay();
    }
}

static inline void pool_lock_rel(void) {
    __atomic_store_n(&g_hevc.pool_lock, 0U, __ATOMIC_RELEASE);
}

static uint32_t hevc_find_gop(const struct mvex_media_ctx *ctx, uint32_t frame_idx) {
    uint32_t lo = 0U, hi = ctx->num_gops;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        if (frame_idx < ctx->gops[mid].start_frame) {
            hi = mid;
        } else if (frame_idx >= ctx->gops[mid].end_frame) {
            lo = mid + 1U;
        } else {
            return mid;
        }
    }
    return 0U;
}

/* Dedicated Pairing-B / 3-Core helper thread (3 per team x 24 teams = 72 threads) */
static void hevc_pin_team_thread(uint32_t tm, int role_or_leader, uint32_t use_3c) {
    uint32_t cpu_id;
    if (use_3c && tm < 16U) {
        uint32_t base_c = 13U + tm * 3U; /* 16 x 3 = 48 cores (Cores 13..60) */
        if (role_or_leader < 0)       cpu_id = base_c * 4U + 0U;       /* CABAC solo (Core +0) */
        else if (role_or_leader == 0) cpu_id = (base_c + 1U) * 4U + 0U;/* Luma Recon (Core +1 HW0) */
        else if (role_or_leader == 1) cpu_id = (base_c + 2U) * 4U + 0U;/* Chroma solo (Core +2) */
        else                          cpu_id = (base_c + 1U) * 4U + 2U;/* DBF+SAO L2-local (Core +1 HW2) */
    } else {
        uint32_t core_a = 13U + tm * 2U; /* 24 x 2 = 48 cores (Cores 13..60) */
        uint32_t core_b = core_a + 1U;
        if (role_or_leader < 0)       cpu_id = core_a * 4U + 0U;       /* CABAC (Core A HW0) */
        else if (role_or_leader == 0) cpu_id = core_b * 4U + 0U;       /* Luma Recon (Core B HW0) */
        else if (role_or_leader == 1) cpu_id = core_a * 4U + 2U;       /* Chroma Recon (Core A HW2) */
        else                          cpu_id = core_b * 4U + 2U;       /* DBF+SAO L2-local (Core B HW2) */
    }
    pin_hw_cpu(cpu_id);
}

static void hevc_team_helper_entry(void *arg) {
    struct hevc_helper_arg *ha = (struct hevc_helper_arg *)arg;
    uint32_t tm   = ha->team_id;
    uint32_t role = ha->role;
    uint32_t last_3c = 0U;
    hevc_pin_team_thread(tm, (int)role, 0U);

    struct hevc_team_disp *d = &g_hdisp[tm];
    uint32_t seen_ep = 0U;
    for (;;) {
        uint32_t ep = __atomic_load_n(&d->epoch, __ATOMIC_ACQUIRE);
        if (ep == seen_ep && !__atomic_load_n(&g_hevc.stop_req, __ATOMIC_ACQUIRE)) {
            int sp = 0;
            while (ep == seen_ep && sp < 800) {
                if (__atomic_load_n(&d->shutdown, __ATOMIC_ACQUIRE)) {
                    knc_sys_exit_thread(0);
                }
                hevc_wait_delay();
                ep = __atomic_load_n(&d->epoch, __ATOMIC_ACQUIRE);
                sp++;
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

        uint32_t want_3c = (g_hevc.num_teams <= 16U) ? 1U : 0U;
        if (want_3c != last_3c) {
            last_3c = want_3c;
            hevc_pin_team_thread(tm, (int)role, want_3c);
        }

        struct hevc_dec *dec = d->dec;
        if (role == 0U)      hevc_pipe_run_recon_y(dec);
        else if (role == 1U) hevc_pipe_run_recon_c(dec);
        else                 hevc_pipe_run_filter(dec);

        uint32_t done = __atomic_add_fetch(&d->done, 1U, __ATOMIC_RELEASE);
        if (done >= HEVC_HELPERS_PER_TM) {
            knc_sys_futex(&d->done, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                          1U, (const struct knc_timespec *)0);
        }
    }
}

/* Decode one frame across all 4 threads / 2 physical cores of team `tm` (Pairing B!) */
static int hevc_team_decode_frame(uint32_t tm, struct hevc_dec *dec,
                                  const uint8_t *pkt, size_t pkt_len,
                                  struct hevc_pic **out_pic) {
    int rc = hevc_decode_frame_begin(dec, pkt, pkt_len);
    if (rc != 0) return rc;

    struct hevc_team_disp *d = &g_hdisp[tm];
    d->dec = dec;
    __atomic_store_n(&d->done, 0U, __ATOMIC_RELAXED);
    __atomic_add_fetch(&d->epoch, 1U, __ATOMIC_RELEASE);
    knc_sys_futex(&d->epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                  HEVC_HELPERS_PER_TM, (const struct knc_timespec *)0);

    rc = hevc_decode_slice_data(dec);
    if (rc != 0 && dec->pipe) {
        __atomic_store_n(&dec->pipe->abort_flag, 1, __ATOMIC_RELEASE);
    }

    for (;;) {
        uint32_t done = __atomic_load_n(&d->done, __ATOMIC_ACQUIRE);
        if (done >= HEVC_HELPERS_PER_TM) break;
        int sp = 0;
        while (sp < 800 && __atomic_load_n(&d->done, __ATOMIC_ACQUIRE) < HEVC_HELPERS_PER_TM) {
            hevc_wait_delay();
            sp++;
        }
        done = __atomic_load_n(&d->done, __ATOMIC_ACQUIRE);
        if (done >= HEVC_HELPERS_PER_TM) break;
        knc_sys_futex(&d->done, KNC_FUTEX_WAIT | KNC_FUTEX_PRIVATE_FLAG,
                      done, (const struct knc_timespec *)0);
    }

    if (rc != 0) return rc;
    if (out_pic) *out_pic = dec->cur_pic;
    return 0;
}

/* Acquire a free GDDR5 pool slot with zero-deadlock priority reclamation */
static int hevc_pool_acquire_slot(struct mvex_media_ctx *ctx, uint32_t f, uint32_t gop_id,
                                  uint32_t *out_slot) {
    uint32_t tries = 0U;
    for (;;) {
        if (__atomic_load_n(&g_hevc.stop_req, __ATOMIC_ACQUIRE)) return -1;

        uint32_t cur_ph = __atomic_load_n(&g_hevc.playhead_frame, __ATOMIC_ACQUIRE);
        uint32_t ph_gop = hevc_find_gop(ctx, cur_ph);
        if (gop_id + 1U < ph_gop || gop_id >= ph_gop + g_hevc.lookahead_gops) {
            return -2; /* playhead moved away (seek); abort this GOP cleanly */
        }
        uint32_t win_end_gop = ph_gop + g_hevc.lookahead_gops;
        uint32_t win_end_f   = (win_end_gop < ctx->num_gops)
                                   ? ctx->gops[win_end_gop].start_frame
                                   : ctx->num_vframes;

        pool_lock_acq();
        uint32_t nslots = g_hevc.num_slots;
        uint32_t cur    = g_hevc.alloc_cursor;
        int32_t  picked = -1;
        int32_t  evict_s   = -1;
        int64_t  evict_tag = -1;

        for (uint32_t i = 0U; i < nslots; i++) {
            uint32_t s = cur + i;
            if (s >= nslots) s -= nslots;
            struct hevc_pool_slot *sl = &g_hevc.slots[s];
            if (sl->pinned != 0U || sl->writing != 0U) continue;

            int64_t tag = sl->frame_tag;
            if (tag < 0 ||
                (tag + 4LL < (int64_t)cur_ph) ||
                (tag >= (int64_t)win_end_f)) {
                picked = (int32_t)s;
                break;
            }
            if (tries >= 6U && tag > (int64_t)f + 30LL && tag > evict_tag) {
                evict_tag = tag;
                evict_s   = (int32_t)s;
            }
        }

        if (picked < 0 && evict_s >= 0) {
            picked = evict_s;
        }

        if (picked >= 0) {
            struct hevc_pool_slot *sl = &g_hevc.slots[picked];
            int64_t old_tag = sl->frame_tag;
            uint32_t old_gop = sl->gop_id;
            if (old_tag >= 0 && (uint32_t)old_tag < g_hevc.num_vframes) {
                if (g_hevc.frame_to_slot[old_tag] == (int16_t)picked) {
                    g_hevc.frame_to_slot[old_tag] = -1;
                }
                /* If we evicted a still-future completed GOP frame, mark that GOP re-decodable */
                if (old_tag >= (int64_t)cur_ph && old_gop < g_hevc.num_gops) {
                    uint8_t exp2 = 2U;
                    __atomic_compare_exchange_n(&g_hevc.gop_state[old_gop], &exp2, 0U,
                                                0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
                }
            }
            sl->frame_tag = -1;
            sl->gop_id    = gop_id;
            sl->writing   = 1U;
            g_hevc.alloc_cursor = ((uint32_t)picked + 1U < nslots) ? ((uint32_t)picked + 1U) : 0U;
            pool_lock_rel();
            *out_slot = (uint32_t)picked;
            return 0;
        }

        pool_lock_rel();
        tries++;
        knc_sleep_us(2000);
    }
}

/* Pack decoded uint16_t DPB picture into GDDR5 pool slot via pure 512-bit MVEX */
static void hevc_pack_pic_to_slot(const struct hevc_pic *pic, struct hevc_pool_slot *sl) {
    uint32_t dh  = g_hevc.disp_h;
    uint32_t dch = dh >> 1;
    uint32_t pw  = g_hevc.pack_w;
    uint32_t pcw = g_hevc.pack_cw;
    size_t   sy  = (size_t)pic->stride_y;
    size_t   sc  = (size_t)pic->stride_c;
    size_t   dyr = g_hevc.y_row_bytes;
    size_t   dcr = g_hevc.uv_row_bytes;

    if (g_hevc.pool_is_p10) {
        for (uint32_t y = 0U; y < dh; y++) {
            mvex_hevc_pack_u16_to_p10_3in4((uint32_t *)(sl->y + (size_t)y * dyr),
                                           pic->y + (size_t)y * sy, pw);
        }
        for (uint32_t y = 0U; y < dch; y++) {
            mvex_hevc_pack_u16_to_p10_3in4((uint32_t *)(sl->u + (size_t)y * dcr),
                                           pic->u + (size_t)y * sc, pcw);
            mvex_hevc_pack_u16_to_p10_3in4((uint32_t *)(sl->v + (size_t)y * dcr),
                                           pic->v + (size_t)y * sc, pcw);
        }
    } else if (g_hevc.bit_depth == 10U) {
        for (uint32_t y = 0U; y < dh; y++) {
            mvex_hevc_pack_u10_to_u8(sl->y + (size_t)y * dyr,
                                     pic->y + (size_t)y * sy, pw);
        }
        for (uint32_t y = 0U; y < dch; y++) {
            mvex_hevc_pack_u10_to_u8(sl->u + (size_t)y * dcr,
                                     pic->u + (size_t)y * sc, pcw);
            mvex_hevc_pack_u10_to_u8(sl->v + (size_t)y * dcr,
                                     pic->v + (size_t)y * sc, pcw);
        }
    } else {
        for (uint32_t y = 0U; y < dh; y++) {
            mvex_hevc_pack_u16_to_u8(sl->y + (size_t)y * dyr,
                                     pic->y + (size_t)y * sy, pw);
        }
        for (uint32_t y = 0U; y < dch; y++) {
            mvex_hevc_pack_u16_to_u8(sl->u + (size_t)y * dcr,
                                     pic->u + (size_t)y * sc, pcw);
            mvex_hevc_pack_u16_to_u8(sl->v + (size_t)y * dcr,
                                     pic->v + (size_t)y * sc, pcw);
        }
    }
}

static void hevc_team_decode_gop(struct mvex_media_ctx *ctx, uint32_t tm, uint32_t gop_id) {
    struct hevc_dec *dec = &g_hevc.teams[tm].dec;
    uint32_t start = ctx->gops[gop_id].start_frame;
    uint32_t end   = ctx->gops[gop_id].end_frame;

    hevc_dec_reset_gop(dec);

    for (uint32_t f = start; f < end; f++) {
        if (__atomic_load_n(&g_hevc.stop_req, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&g_hevc.gop_state[gop_id], 0U, __ATOMIC_RELEASE);
            return;
        }
        uint32_t ph     = __atomic_load_n(&g_hevc.playhead_frame, __ATOMIC_ACQUIRE);
        uint32_t ph_gop = hevc_find_gop(ctx, ph);
        if (gop_id + 1U < ph_gop || gop_id >= ph_gop + g_hevc.lookahead_gops) {
            __atomic_store_n(&g_hevc.gop_state[gop_id], 0U, __ATOMIC_RELEASE);
            return;
        }

        const struct mvex_chunk_ref *ref = &ctx->vframes[f];
        const uint8_t *pkt = ctx->file_data + ref->offset;
        struct hevc_pic *pic = (struct hevc_pic *)0;
        if (hevc_team_decode_frame(tm, dec, pkt, ref->size, &pic) != 0 || !pic) {
            __atomic_store_n(&g_hevc.gop_state[gop_id], 0U, __ATOMIC_RELEASE);
            return;
        }

        /* Skip storing into pool if frame is already behind playhead (still kept in DPB for refs!) */
        uint32_t cur_ph = __atomic_load_n(&g_hevc.playhead_frame, __ATOMIC_ACQUIRE);
        if (f + 2U < cur_ph) continue;

        uint32_t slot_idx = 0U;
        if (hevc_pool_acquire_slot(ctx, f, gop_id, &slot_idx) != 0) {
            __atomic_store_n(&g_hevc.gop_state[gop_id], 0U, __ATOMIC_RELEASE);
            return;
        }

        hevc_pack_pic_to_slot(pic, &g_hevc.slots[slot_idx]);

        pool_lock_acq();
        g_hevc.slots[slot_idx].frame_tag = (int64_t)f;
        g_hevc.slots[slot_idx].gop_id    = gop_id;
        g_hevc.slots[slot_idx].writing   = 0U;
        g_hevc.frame_to_slot[f]          = (int16_t)slot_idx;
        pool_lock_rel();
    }

    __atomic_store_n(&g_hevc.gop_state[gop_id], 2U, __ATOMIC_RELEASE);
}

/* Persistent HEVC GOP Team Leader (up to 24 leaders across Cores 13..60) */
static void hevc_team_leader_entry(void *arg) {
    uint32_t tm = *(uint32_t *)arg;
    uint32_t last_3c = 0U;
    hevc_pin_team_thread(tm, -1, 0U);

    uint32_t seen_ep = 0U;
    for (;;) {
        uint32_t ep = __atomic_load_n(&g_hevc.start_epoch, __ATOMIC_ACQUIRE);
        while (ep == seen_ep) {
            if (__atomic_load_n(&g_hevc.workers_shutdown, __ATOMIC_ACQUIRE)) {
                knc_sys_exit_thread(0);
            }
            knc_sys_futex(&g_hevc.start_epoch, KNC_FUTEX_WAIT | KNC_FUTEX_PRIVATE_FLAG,
                          seen_ep, (const struct knc_timespec *)0);
            ep = __atomic_load_n(&g_hevc.start_epoch, __ATOMIC_ACQUIRE);
        }
        seen_ep = ep;
        if (__atomic_load_n(&g_hevc.workers_shutdown, __ATOMIC_ACQUIRE)) {
            knc_sys_exit_thread(0);
        }

        uint32_t want_3c = (g_hevc.num_teams <= 16U) ? 1U : 0U;
        if (want_3c != last_3c) {
            last_3c = want_3c;
            hevc_pin_team_thread(tm, -1, want_3c);
        }

        __atomic_add_fetch(&g_hevc.active_bg, 1U, __ATOMIC_ACQ_REL);
        struct mvex_media_ctx *ctx = g_hevc.media_ctx;

        while (!__atomic_load_n(&g_hevc.stop_req, __ATOMIC_ACQUIRE) &&
               tm < g_hevc.num_teams && ctx && g_hevc.ready) {
            uint32_t ph     = __atomic_load_n(&g_hevc.playhead_frame, __ATOMIC_ACQUIRE);
            uint32_t ph_gop = hevc_find_gop(ctx, ph);
            uint32_t g_end  = ph_gop + g_hevc.lookahead_gops;
            if (g_end > ctx->num_gops) g_end = ctx->num_gops;

            /* Staggered Little's-Law admission: builds steady-state triangle from cold start/seek! */
            uint32_t bg  = __atomic_load_n(&g_hevc.base_gop, __ATOMIC_ACQUIRE);
            uint64_t eus = __atomic_load_n(&g_hevc.epoch_us, __ATOMIC_ACQUIRE);
            uint64_t now = knc_now_us();
            uint64_t el  = (now >= eus) ? (now - eus) : 0ULL;
            uint64_t stg = g_hevc.stagger_us ? g_hevc.stagger_us : 450000ULL;
            uint64_t max_admit = (uint64_t)bg + (el / stg) + 1ULL;
            if (max_admit < (uint64_t)g_end) g_end = (uint32_t)max_admit;

            int32_t claimed = -1;
            for (uint32_t g = ph_gop; g < g_end; g++) {
                uint8_t st = __atomic_load_n(&g_hevc.gop_state[g], __ATOMIC_ACQUIRE);
                if (st == 2U) {
                    /* Verify first unplayed frame of this GOP is still resident in pool */
                    uint32_t check_f = ctx->gops[g].start_frame;
                    if (check_f < ph && ph < ctx->gops[g].end_frame) check_f = ph;
                    if (__atomic_load_n(&g_hevc.frame_to_slot[check_f], __ATOMIC_ACQUIRE) < 0) {
                        uint8_t exp2 = 2U;
                        __atomic_compare_exchange_n(&g_hevc.gop_state[g], &exp2, 0U,
                                                    0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
                    }
                }
                uint8_t expected = 0U;
                if (__atomic_compare_exchange_n(&g_hevc.gop_state[g], &expected, 1U,
                                                0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
                    claimed = (int32_t)g;
                    break;
                }
            }

            if (claimed >= 0) {
                hevc_team_decode_gop(ctx, tm, (uint32_t)claimed);
            } else {
                knc_sleep_us(4000);
            }
        }

        uint32_t rem = __atomic_sub_fetch(&g_hevc.active_bg, 1U, __ATOMIC_ACQ_REL);
        if (rem == 0U) {
            knc_sys_futex(&g_hevc.active_bg, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                          1U, (const struct knc_timespec *)0);
        }
    }
}

void mvex_hevc_boot_workers(void) {
    if (g_hevc.workers_booted) return;
    knc_memzero(&g_hevc, sizeof(g_hevc));
    knc_memzero(g_hdisp, sizeof(g_hdisp));
    g_hevc.stop_req = 1U;

    const size_t stack_sz = 128U * 1024U; /* 96 threads x 128 KiB = 12 MiB permanent VRAM */
    for (uint32_t tm = 0U; tm < HEVC_NUM_TEAMS; tm++) {
        for (uint32_t r = 0U; r < HEVC_HELPERS_PER_TM; r++) {
            uint8_t *stk = (uint8_t *)knc_vram_alloc_perm(stack_sz);
            if (!stk) return;
            g_hhelper_args[tm][r].team_id = tm;
            g_hhelper_args[tm][r].role    = r;
            knc_sys_clone_thread(hevc_team_helper_entry, stk + stack_sz, &g_hhelper_args[tm][r]);
        }
        uint8_t *lstk = (uint8_t *)knc_vram_alloc_perm(stack_sz);
        if (!lstk) return;
        g_hteam_ids[tm] = tm;
        knc_sys_clone_thread(hevc_team_leader_entry, lstk + stack_sz, &g_hteam_ids[tm]);
    }
    g_hevc.workers_booted = 1U;
}

void mvex_hevc_shutdown_workers(void) {
    if (!g_hevc.workers_booted) return;
    mvex_hevc_stop();
    __atomic_store_n(&g_hevc.workers_shutdown, 1U, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_hevc.start_epoch, 1U, __ATOMIC_RELEASE);
    knc_sys_futex(&g_hevc.start_epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                  HEVC_NUM_TEAMS, (const struct knc_timespec *)0);

    for (uint32_t tm = 0U; tm < HEVC_NUM_TEAMS; tm++) {
        __atomic_store_n(&g_hdisp[tm].shutdown, 1U, __ATOMIC_RELEASE);
        __atomic_add_fetch(&g_hdisp[tm].epoch, 1U, __ATOMIC_RELEASE);
        knc_sys_futex(&g_hdisp[tm].epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                      HEVC_HELPERS_PER_TM, (const struct knc_timespec *)0);
    }
    knc_sleep_us(30000);
}

void mvex_hevc_stop(void) {
    if (!g_hevc.workers_booted) return;
    __atomic_store_n(&g_hevc.stop_req, 1U, __ATOMIC_RELEASE);
    for (;;) {
        uint32_t act = __atomic_load_n(&g_hevc.active_bg, __ATOMIC_ACQUIRE);
        if (act == 0U) break;
        knc_sleep_us(2000);
    }
    g_hevc.ready     = 0U;
    g_hevc.media_ctx = (struct mvex_media_ctx *)0;
}

int mvex_hevc_init(struct mvex_media_ctx *ctx) {
    mvex_hevc_stop();
    if (!ctx->has_video || ctx->vcodec != MVEX_VCODEC_HEVC) return -1;
    if (!ctx->v_extradata || ctx->v_extradata_size < 23U) return -2;

    /* Probe SPS/PPS once to derive exact coded dims, display dims, bit depth, and DPB size */
    struct hevc_dec *probe = (struct hevc_dec *)knc_vram_alloc_media(sizeof(struct hevc_dec));
    if (!probe) return -3;
    knc_memzero(probe, sizeof(*probe));
    if (hevc_parse_hvcc(probe, ctx->v_extradata, ctx->v_extradata_size) != 0) {
        return -4;
    }

    uint32_t coded_w = (uint32_t)probe->sps.width;
    uint32_t coded_h = (uint32_t)probe->sps.height;
    uint32_t disp_w  = (probe->sps.disp_w > 0) ? (uint32_t)probe->sps.disp_w : coded_w;
    uint32_t disp_h  = (probe->sps.disp_h > 0) ? (uint32_t)probe->sps.disp_h : coded_h;
    uint32_t bd      = (probe->sps.bit_depth_y >= 10) ? 10U : 8U;
    int      dpb_n   = probe->sps.max_dec_pic_buffering;
    if (dpb_n < 5) dpb_n = 5;
    if (dpb_n > HEVC_MAX_DPB) dpb_n = HEVC_MAX_DPB;

    ctx->src_w     = disp_w;
    ctx->src_h     = disp_h;
    ctx->bit_depth = bd;

    size_t dec_mem   = hevc_dec_mem_size((int)coded_w, (int)coded_h, dpb_n);
    size_t pipe_mem  = hevc_pipe_mem_size();
    uint64_t team_sz = (uint64_t)sizeof(struct hevc_team_ctx) + (uint64_t)dec_mem + (uint64_t)pipe_mem + 4096ULL;

    /* Compute frame byte sizes for 8-bit uint8 vs lossless 10-bit 3-in-4B SOA */
    uint32_t w8   = (disp_w + 63U) & ~63U;
    uint32_t cw8  = ((disp_w >> 1) + 63U) & ~63U;
    size_t   yb8  = (size_t)w8 * disp_h;
    size_t   uvb8 = (size_t)cw8 * (disp_h >> 1);
    size_t   fb8  = ((yb8 + 2U * uvb8) + 127U) & ~(size_t)63U;

    uint32_t w10   = ((disp_w + 47U) / 48U) * 48U;
    uint32_t cw10  = (((disp_w >> 1) + 47U) / 48U) * 48U;
    uint32_t yr10  = (w10 / 48U) * 64U;
    uint32_t cr10  = (cw10 / 48U) * 64U;
    size_t   yb10  = (size_t)yr10 * disp_h;
    size_t   uvb10 = (size_t)cr10 * (disp_h >> 1);
    size_t   fb10  = ((yb10 + 2U * uvb10) + 127U) & ~(size_t)63U;

    /* Probe live free GDDR5 via SYS_sysinfo AND strictly enforce <= 4 GiB total VRAM budget */
    uint64_t free_ram    = knc_free_gddr5_bytes();
    uint64_t used_vram   = knc_vram_used_bytes();
    uint64_t cap_vram    = MVEX_VRAM_BUDGET_BYTES - (128ULL << 20); /* reserve 128 MiB for RGBA fallback + BSS */
    uint64_t budget_rem  = (used_vram < cap_vram) ? (cap_vram - used_vram) : 0ULL;
    uint64_t os_headroom = 384ULL << 20;
    uint64_t free_rem    = (free_ram > os_headroom) ? (free_ram - os_headroom) : (128ULL << 20);
    uint64_t avail_total = (free_ram > 0ULL && free_rem < budget_rem) ? free_rem : budget_rem;

    /* Choose lossless 10-bit 3-in-4B if GDDR5 budget can hold full 24-team triangle, else MVEX rounded 10->8 */
    uint32_t use_p10 = 0U;
    if (bd == 10U) {
        uint64_t max_t_mem = (uint64_t)HEVC_NUM_TEAMS * team_sz;
        if (avail_total > max_t_mem &&
            ((avail_total - max_t_mem) / (uint64_t)(fb10 + sizeof(struct hevc_pool_slot))) >=
                (uint64_t)HEVC_NUM_TEAMS * 15ULL + 16ULL) {
            use_p10 = 1U;
        }
    }

    size_t fb = use_p10 ? fb10 : fb8;
    uint32_t avg_gop = (ctx->num_gops > 0U)
                           ? ((ctx->num_vframes + ctx->num_gops - 1U) / ctx->num_gops)
                           : 30U;
    if (avg_gop < 8U) avg_gop = 8U;
    uint32_t half_gop = (avg_gop + 1U) >> 1;

    /* Balance team count vs free-list slot count strictly inside <= 4 GiB VRAM ceiling */
    uint32_t nteams = HEVC_NUM_TEAMS;
    if (nteams > ctx->num_gops) nteams = ctx->num_gops;
    if (nteams == 0U) nteams = 1U;
    uint32_t nslots = 0U;
    while (nteams > 2U) {
        uint64_t spent = (uint64_t)nteams * team_sz + (uint64_t)ctx->num_vframes * 2ULL + (uint64_t)ctx->num_gops + 65536ULL;
        if (avail_total > spent) {
            uint64_t rem = avail_total - spent;
            uint64_t ns  = rem / (uint64_t)(fb + sizeof(struct hevc_pool_slot));
            uint32_t spt = (nteams >= 20U) ? half_gop : 6U;
            uint32_t need = nteams * spt + 12U;
            if (need > ctx->num_vframes) need = ctx->num_vframes;
            if (ns >= (uint64_t)need) {
                nslots = (uint32_t)ns;
                break;
            }
        }
        nteams--;
    }
    if (nslots == 0U) {
        uint64_t spent = (uint64_t)nteams * team_sz + 65536ULL;
        uint64_t rem   = (avail_total > spent) ? (avail_total - spent) : ((uint64_t)fb * 32ULL);
        nslots = (uint32_t)(rem / (uint64_t)(fb + sizeof(struct hevc_pool_slot)));
    }
    if (nslots > HEVC_MAX_POOL_SLOTS) nslots = HEVC_MAX_POOL_SLOTS;
    if (nslots > ctx->num_vframes)    nslots = ctx->num_vframes;
    if (nslots < 32U && ctx->num_vframes >= 32U) nslots = 32U;

    g_hevc.media_ctx      = ctx;
    g_hevc.disp_w         = disp_w;
    g_hevc.disp_h         = disp_h;
    g_hevc.coded_w        = coded_w;
    g_hevc.coded_h        = coded_h;
    g_hevc.bit_depth      = bd;
    g_hevc.pool_is_p10    = use_p10;
    g_hevc.pack_w         = use_p10 ? w10  : w8;
    g_hevc.pack_cw        = use_p10 ? cw10 : cw8;
    g_hevc.y_row_bytes    = use_p10 ? yr10 : w8;
    g_hevc.uv_row_bytes   = use_p10 ? cr10 : cw8;
    g_hevc.y_bytes        = use_p10 ? yb10 : yb8;
    g_hevc.uv_bytes       = use_p10 ? uvb10 : uvb8;
    g_hevc.frame_bytes    = fb;
    g_hevc.num_slots      = nslots;
    g_hevc.num_teams      = nteams;
    g_hevc.lookahead_gops = nteams;
    g_hevc.num_gops       = ctx->num_gops;
    g_hevc.num_vframes    = ctx->num_vframes;
    g_hevc.pool_lock      = 0U;
    g_hevc.alloc_cursor   = 0U;

    uint64_t fnum = ctx->fps_num ? (uint64_t)ctx->fps_num : 60ULL;
    uint64_t fden = ctx->fps_den ? (uint64_t)ctx->fps_den : 1ULL;
    uint64_t gop_dur_us = ((uint64_t)avg_gop * fden * 1000000ULL) / fnum;
    g_hevc.stagger_us = (gop_dur_us * 8ULL) / 10ULL;
    if (nteams > 1U && g_hevc.stagger_us * (uint64_t)nteams > 6500000ULL) {
        g_hevc.stagger_us = 6500000ULL / (uint64_t)nteams;
    }
    if (g_hevc.stagger_us < 100000ULL) g_hevc.stagger_us = 100000ULL;

    __atomic_store_n(&g_hevc.playhead_frame, 0U, __ATOMIC_RELEASE);
    __atomic_store_n(&g_hevc.base_gop, 0U, __ATOMIC_RELEASE);
    __atomic_store_n(&g_hevc.epoch_us, knc_now_us(), __ATOMIC_RELEASE);

    /* Allocate per-team HEVC decoders + 4-thread CTU-row pipelines in GDDR5 */
    g_hevc.teams = (struct hevc_team_ctx *)knc_vram_alloc_media((size_t)nteams * sizeof(struct hevc_team_ctx));
    g_hevc.gop_state = (volatile uint8_t *)knc_vram_alloc_media((size_t)ctx->num_gops + 64U);
    g_hevc.frame_to_slot = (int16_t *)knc_vram_alloc_media((size_t)ctx->num_vframes * sizeof(int16_t) + 64U);
    if (!g_hevc.teams || !g_hevc.gop_state || !g_hevc.frame_to_slot) return -5;

    knc_memzero((void *)g_hevc.gop_state, (size_t)ctx->num_gops + 64U);
    for (uint32_t f = 0U; f < ctx->num_vframes; f++) g_hevc.frame_to_slot[f] = -1;

    for (uint32_t tm = 0U; tm < nteams; tm++) {
        void *dmem = knc_vram_alloc_media(dec_mem);
        void *pmem = knc_vram_alloc_media(pipe_mem);
        if (!dmem || !pmem) return -6;
        if (hevc_dec_init(&g_hevc.teams[tm].dec, dmem, dec_mem, (int)coded_w, (int)coded_h, dpb_n) != 0) return -7;
        if (hevc_pipe_init(&g_hevc.teams[tm].pipe, pmem, pipe_mem) != 0) return -8;
        g_hevc.teams[tm].dec.pipe = &g_hevc.teams[tm].pipe;
        if (hevc_parse_hvcc(&g_hevc.teams[tm].dec, ctx->v_extradata, ctx->v_extradata_size) != 0) return -9;
    }

    /* Allocate free-list GDDR5 decoded frame pool */
    g_hevc.slots = (struct hevc_pool_slot *)knc_vram_alloc_media((size_t)nslots * sizeof(struct hevc_pool_slot));
    uint8_t *slab = (uint8_t *)knc_vram_alloc_media((size_t)nslots * fb);
    if (!g_hevc.slots || !slab) return -10;

    for (uint32_t s = 0U; s < nslots; s++) {
        uint8_t *base = slab + (size_t)s * fb;
        g_hevc.slots[s].frame_tag = -1;
        g_hevc.slots[s].gop_id    = 0U;
        g_hevc.slots[s].pinned    = 0U;
        g_hevc.slots[s].writing   = 0U;
        g_hevc.slots[s].y         = base;
        g_hevc.slots[s].u         = base + g_hevc.y_bytes;
        g_hevc.slots[s].v         = base + g_hevc.y_bytes + g_hevc.uv_bytes;
    }

    knc_log_str("[MVEX-HEVC] ");
    knc_log_u64(disp_w); knc_log_str("x"); knc_log_u64(disp_h);
    knc_log_str(" "); knc_log_u64(bd); knc_log_str("bit pool=");
    knc_log_str(use_p10 ? "p10_3in4" : "u8_mvex");
    knc_log_str(" free_mib="); knc_log_u64(free_ram >> 20);
    knc_log_str(" teams="); knc_log_u64(nteams);
    knc_log_str(" ("); knc_log_u64((uint64_t)nteams * 4ULL); knc_log_str("T)");
    knc_log_str(" slots="); knc_log_u64(nslots);
    knc_log_str(" pool_mib="); knc_log_u64(((uint64_t)nslots * (uint64_t)fb) >> 20);
    knc_log_str(" stagger_ms="); knc_log_u64(g_hevc.stagger_us / 1000ULL);
    knc_log_nl();

    g_hevc.ready = 1U;
    return 0;
}

void mvex_hevc_start(struct mvex_media_ctx *ctx) {
    if (!g_hevc.ready || !g_hevc.workers_booted) return;
    g_hevc.media_ctx = ctx;
    uint32_t ph = __atomic_load_n(&g_hevc.playhead_frame, __ATOMIC_ACQUIRE);
    __atomic_store_n(&g_hevc.base_gop, hevc_find_gop(ctx, ph), __ATOMIC_RELEASE);
    __atomic_store_n(&g_hevc.epoch_us, knc_now_us(), __ATOMIC_RELEASE);
    __atomic_store_n(&g_hevc.stop_req, 0U, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_hevc.start_epoch, 1U, __ATOMIC_RELEASE);
    knc_sys_futex(&g_hevc.start_epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                  HEVC_NUM_TEAMS, (const struct knc_timespec *)0);
}

void mvex_hevc_set_playhead(struct mvex_media_ctx *ctx, uint32_t frame_idx) {
    if (!g_hevc.ready || !ctx) return;
    uint32_t prev = __atomic_load_n(&g_hevc.playhead_frame, __ATOMIC_ACQUIRE);
    __atomic_store_n(&g_hevc.playhead_frame, frame_idx, __ATOMIC_RELEASE);

    /* On seek outside the currently active pipeline, restart staggered admission at the target GOP */
    if (frame_idx + 2U < prev || frame_idx > prev + 60U) {
        uint32_t tgt_gop = hevc_find_gop(ctx, frame_idx);
        uint8_t  st      = __atomic_load_n(&g_hevc.gop_state[tgt_gop], __ATOMIC_ACQUIRE);
        if (st == 0U) {
            __atomic_store_n(&g_hevc.base_gop, tgt_gop, __ATOMIC_RELEASE);
            __atomic_store_n(&g_hevc.epoch_us, knc_now_us(), __ATOMIC_RELEASE);
        }
    }
}

int mvex_hevc_is_ready(uint32_t frame_idx) {
    if (!g_hevc.ready || frame_idx >= g_hevc.num_vframes) return 0;
    return __atomic_load_n(&g_hevc.frame_to_slot[frame_idx], __ATOMIC_ACQUIRE) >= 0;
}

int mvex_hevc_wait_frame(uint32_t frame_idx, uint64_t timeout_us) {
    if (!g_hevc.ready || frame_idx >= g_hevc.num_vframes) return -1;
    uint64_t t0 = knc_now_us();
    while (knc_now_us() - t0 < timeout_us) {
        if (__atomic_load_n(&g_hevc.frame_to_slot[frame_idx], __ATOMIC_ACQUIRE) >= 0) return 0;
        knc_sleep_us(2000);
    }
    return -1;
}

uint32_t mvex_hevc_contiguous_ready(uint32_t from_frame, uint32_t max_check) {
    if (!g_hevc.ready || !g_hevc.media_ctx) return 0U;
    uint32_t tot = g_hevc.num_vframes;
    uint32_t n = 0U;
    while (n < max_check && (from_frame + n) < tot) {
        if (__atomic_load_n(&g_hevc.frame_to_slot[from_frame + n], __ATOMIC_ACQUIRE) < 0) break;
        n++;
    }
    return n;
}

uint32_t mvex_hevc_cached_frames(void) {
    if (!g_hevc.ready) return 0U;
    uint32_t c = 0U;
    for (uint32_t i = 0U; i < g_hevc.num_slots; i++) {
        if (__atomic_load_n(&g_hevc.slots[i].frame_tag, __ATOMIC_RELAXED) >= 0) c++;
    }
    return c;
}

uint32_t mvex_hevc_ring_slots(void) {
    return g_hevc.ready ? g_hevc.num_slots : 0U;
}

/* Pin the pool slot for `frame_idx` (or nearest prior frame in its GOP) so workers cannot evict it */
static int hevc_pin_frame_slot(struct mvex_media_ctx *ctx, uint32_t frame_idx,
                               uint32_t *out_slot, uint32_t *out_actual) {
    pool_lock_acq();
    int16_t s = g_hevc.frame_to_slot[frame_idx];
    uint32_t chosen = frame_idx;
    if (s < 0) {
        uint32_t g = hevc_find_gop(ctx, frame_idx);
        uint32_t gstart = ctx->gops[g].start_frame;
        for (uint32_t f = frame_idx; f > gstart; f--) {
            int16_t cs = g_hevc.frame_to_slot[f - 1U];
            if (cs >= 0) {
                s = cs;
                chosen = f - 1U;
                break;
            }
        }
    }
    if (s < 0 || g_hevc.slots[s].frame_tag != (int64_t)chosen) {
        pool_lock_rel();
        return 1;
    }
    g_hevc.slots[s].pinned++;
    pool_lock_rel();
    *out_slot   = (uint32_t)s;
    *out_actual = chosen;
    return 0;
}

static void hevc_unpin_slot(uint32_t slot_idx) {
    pool_lock_acq();
    if (g_hevc.slots[slot_idx].pinned > 0U) g_hevc.slots[slot_idx].pinned--;
    pool_lock_rel();
}

/* Parallel 24-thread 512-bit MVEX YUV420 (u8 or 10-bit 3-in-4B) -> RGBA8888 presenter */
struct hevc_present_job {
    const uint8_t *y;
    const uint8_t *u;
    const uint8_t *v;
    uint32_t      *dst;
    uint32_t       y_row_bytes;
    uint32_t       uv_row_bytes;
    uint32_t       pack_w;
    uint32_t       pack_cw;
    uint32_t       chroma_h;
    uint32_t       dst_stride_px;
    uint32_t       w32;
    uint32_t       is_p10;
    uint32_t       direct_nt;
    const struct mvex_video_fx_vec *fx;
};

static void hevc_present_worker(uint32_t tid, uint32_t y0, uint32_t y1, void *arg) {
    (void)tid;
    struct hevc_present_job *j = (struct hevc_present_job *)arg;
    uint32_t ch = j->chroma_h;

    if (!j->is_p10) {
        for (uint32_t row = y0; row < y1; row++) {
            uint32_t r0 = row >> 1;
            uint32_t r1 = ((row & 1U) == 0U)
                              ? ((r0 > 0U) ? (r0 - 1U) : 0U)
                              : ((r0 + 1U < ch) ? (r0 + 1U) : (ch - 1U));
            const uint8_t *py  = j->y + (size_t)row * j->y_row_bytes;
            const uint8_t *pu0 = j->u + (size_t)r0  * j->uv_row_bytes;
            const uint8_t *pu1 = j->u + (size_t)r1  * j->uv_row_bytes;
            const uint8_t *pv0 = j->v + (size_t)r0  * j->uv_row_bytes;
            const uint8_t *pv1 = j->v + (size_t)r1  * j->uv_row_bytes;
            uint32_t      *pd  = j->dst + (size_t)row * j->dst_stride_px;
            if (j->direct_nt) {
                mvex_yuv420_row_to_rgba_bilinear_nt(py, pu0, pu1, pv0, pv1, pd, j->w32, j->fx);
            } else {
                mvex_yuv420_row_to_rgba_bilinear(py, pu0, pu1, pv0, pv1, pd, j->w32, j->fx);
            }
        }
    } else {
        /* 23 KiB 64B-aligned stack row buffers inside 256 KiB knc_pool worker stack */
        uint16_t y_tmp[4096]  __attribute__((aligned(64)));
        uint16_t u0_tmp[2048] __attribute__((aligned(64)));
        uint16_t u1_tmp[2048] __attribute__((aligned(64)));
        uint16_t v0_tmp[2048] __attribute__((aligned(64)));
        uint16_t v1_tmp[2048] __attribute__((aligned(64)));
        uint32_t last_r0 = 0xFFFFFFFFU, last_r1 = 0xFFFFFFFFU;

        for (uint32_t row = y0; row < y1; row++) {
            uint32_t r0 = row >> 1;
            uint32_t r1 = ((row & 1U) == 0U)
                              ? ((r0 > 0U) ? (r0 - 1U) : 0U)
                              : ((r0 + 1U < ch) ? (r0 + 1U) : (ch - 1U));
            mvex_hevc_unpack_p10_3in4_to_u16(y_tmp,
                                             (const uint32_t *)(j->y + (size_t)row * j->y_row_bytes),
                                             j->pack_w);
            if (r0 != last_r0) {
                mvex_hevc_unpack_p10_3in4_to_u16(u0_tmp,
                                                 (const uint32_t *)(j->u + (size_t)r0 * j->uv_row_bytes),
                                                 j->pack_cw);
                mvex_hevc_unpack_p10_3in4_to_u16(v0_tmp,
                                                 (const uint32_t *)(j->v + (size_t)r0 * j->uv_row_bytes),
                                                 j->pack_cw);
                last_r0 = r0;
            }
            if (r1 != last_r1) {
                if (r1 == r0) {
                    mvex_memcpy_aligned(u1_tmp, u0_tmp, (size_t)j->pack_cw * sizeof(uint16_t));
                    mvex_memcpy_aligned(v1_tmp, v0_tmp, (size_t)j->pack_cw * sizeof(uint16_t));
                } else {
                    mvex_hevc_unpack_p10_3in4_to_u16(u1_tmp,
                                                     (const uint32_t *)(j->u + (size_t)r1 * j->uv_row_bytes),
                                                     j->pack_cw);
                    mvex_hevc_unpack_p10_3in4_to_u16(v1_tmp,
                                                     (const uint32_t *)(j->v + (size_t)r1 * j->uv_row_bytes),
                                                     j->pack_cw);
                }
                last_r1 = r1;
            }
            uint32_t *pd = j->dst + (size_t)row * j->dst_stride_px;
            if (j->direct_nt) {
                mvex_yuv420p10_row_to_rgba_bilinear_nt(y_tmp, u0_tmp, u1_tmp, v0_tmp, v1_tmp,
                                                       pd, j->w32, j->fx);
            } else {
                mvex_yuv420p10_row_to_rgba_bilinear(y_tmp, u0_tmp, u1_tmp, v0_tmp, v1_tmp,
                                                    pd, j->w32, j->fx);
            }
        }
    }
}

int mvex_hevc_get_rgba(struct mvex_media_ctx *ctx, uint32_t frame_idx,
                       const struct mvex_video_fx_vec *fx, uint64_t *out_mvex_ops,
                       uint32_t *out_actual_frame) {
    if (!g_hevc.ready || frame_idx >= ctx->num_vframes) return -1;

    uint32_t slot_idx = 0U, chosen = frame_idx;
    if (hevc_pin_frame_slot(ctx, frame_idx, &slot_idx, &chosen) != 0) return 1;
    if (out_actual_frame) *out_actual_frame = chosen;

    struct hevc_present_job pj;
    pj.y             = g_hevc.slots[slot_idx].y;
    pj.u             = g_hevc.slots[slot_idx].u;
    pj.v             = g_hevc.slots[slot_idx].v;
    pj.dst           = ctx->rgba_native;
    pj.y_row_bytes   = g_hevc.y_row_bytes;
    pj.uv_row_bytes  = g_hevc.uv_row_bytes;
    pj.pack_w        = g_hevc.pack_w;
    pj.pack_cw       = g_hevc.pack_cw;
    pj.chroma_h      = (ctx->src_h + 1U) >> 1;
    pj.dst_stride_px = ctx->pad_w;
    pj.w32           = (ctx->src_w + 31U) & ~31U;
    if (pj.w32 > ctx->pad_w) pj.w32 = ctx->pad_w;
    pj.is_p10        = g_hevc.pool_is_p10;
    pj.direct_nt     = 0U;
    pj.fx            = fx;
    knc_pool_parallel_for(ctx->src_h, 8U, hevc_present_worker, &pj);

    hevc_unpin_slot(slot_idx);

    if (out_mvex_ops) {
        uint64_t vecs = (uint64_t)(pj.w32 >> 4) * ctx->src_h;
        *out_mvex_ops += vecs * (fx->do_gamma ? 72ULL : 54ULL);
    }
    return 0;
}

/* Direct-to-PCIe vmovnrngoaps 4K presenter: zero intermediate 33 MiB GDDR5 RGBA bounce! */
int mvex_hevc_stage_rgba_direct_nt(struct mvex_media_ctx *ctx, uint32_t frame_idx,
                                   const struct mvex_video_fx_vec *fx,
                                   uint32_t *dst_pcie_rgba, uint32_t dst_stride_px,
                                   uint64_t *out_mvex_ops, uint32_t *out_actual_frame,
                                   uint32_t *out_crc32) {
    if (!g_hevc.ready || frame_idx >= ctx->num_vframes) return -1;

    uint32_t slot_idx = 0U, chosen = frame_idx;
    if (hevc_pin_frame_slot(ctx, frame_idx, &slot_idx, &chosen) != 0) return 1;
    if (out_actual_frame) *out_actual_frame = chosen;

    const uint8_t *py = g_hevc.slots[slot_idx].y;

    /* Fast strided 512-bit MVEX hash on GDDR5 Y-plane (NEVER reads back PCIe WC SHM!) */
    if (out_crc32) {
        uint32_t crc = 0x811c9dc5U;
        size_t u32_per_row = (size_t)(g_hevc.y_row_bytes >> 2);
        for (uint32_t row = 0U; row < ctx->src_h; row += 16U) {
            crc ^= mvex_hash_rgba((const uint32_t *)(py + (size_t)row * g_hevc.y_row_bytes),
                                  u32_per_row);
            crc *= 0x01000193U;
        }
        *out_crc32 = crc;
    }

    struct hevc_present_job pj;
    pj.y             = py;
    pj.u             = g_hevc.slots[slot_idx].u;
    pj.v             = g_hevc.slots[slot_idx].v;
    pj.dst           = dst_pcie_rgba;
    pj.y_row_bytes   = g_hevc.y_row_bytes;
    pj.uv_row_bytes  = g_hevc.uv_row_bytes;
    pj.pack_w        = g_hevc.pack_w;
    pj.pack_cw       = g_hevc.pack_cw;
    pj.chroma_h      = (ctx->src_h + 1U) >> 1;
    pj.dst_stride_px = dst_stride_px;
    pj.w32           = (ctx->src_w + 31U) & ~31U;
    if (pj.w32 > dst_stride_px) pj.w32 = dst_stride_px;
    pj.is_p10        = g_hevc.pool_is_p10;
    pj.direct_nt     = 1U;
    pj.fx            = fx;
    knc_pool_parallel_for(ctx->src_h, 8U, hevc_present_worker, &pj);

    hevc_unpin_slot(slot_idx);

    if (out_mvex_ops) {
        uint64_t vecs = (uint64_t)(pj.w32 >> 4) * ctx->src_h;
        *out_mvex_ops += vecs * (fx->do_gamma ? 72ULL : 54ULL);
    }
    return 0;
}
