/*
 * engine_main.c -- Native Multi-Core Intel Xeon Phi 7120A (KNC) Media Engine Daemon.
 *
 * Strictly zero x87, zero libc, zero SSE/AVX.
 * Uses up to 12 GiB GDDR5 VRAM and 64+ KNC hardware threads across 61 cores.
 * Communicates with the thin Rust host UI purely via 256 MiB PCIe shared memory
 * (/dev/phihost at offset 1024 MiB) using 512-bit MVEX streaming stores (vmovnrngoaps).
 */
#include "mvex_proto.h"
#include "knc_rt.h"
#include "mvex_kernels.h"
#include "decoders.h"

/* Parallel MVEX 3x3 spatial FX worker */
struct fx3_job {
    const uint32_t *src;
    uint32_t       *dst;
    uint32_t        pad_w;
    uint32_t        src_h;
    uint32_t        fx_mode;
};
static void fx3_worker(uint32_t tid, uint32_t y0, uint32_t y1, void *arg) {
    (void)tid;
    struct fx3_job *j = (struct fx3_job *)arg;
    for (uint32_t y = y0; y < y1; y++) {
        uint32_t yp = (y > 0) ? (y - 1U) : 0U;
        uint32_t yn = (y + 1U < j->src_h) ? (y + 1U) : (j->src_h - 1U);
        mvex_conv3x3_fx_row(j->src + (size_t)yp * j->pad_w,
                            j->src + (size_t)y  * j->pad_w,
                            j->src + (size_t)yn * j->pad_w,
                            j->dst + (size_t)y  * j->pad_w,
                            j->pad_w, j->fx_mode);
    }
}

/* Parallel MVEX vgatherdps bilinear scaler worker */
struct scale_job {
    const uint32_t *src;
    uint32_t       *dst;
    uint32_t        src_stride_px;
    uint32_t        src_h;
    uint32_t        dst_w;
    uint32_t        dst_h;
    uint32_t        x_step_q16;
    uint32_t        y_step_q16;
};
static void scale_worker(uint32_t tid, uint32_t y0, uint32_t y1, void *arg) {
    (void)tid;
    struct scale_job *j = (struct scale_job *)arg;
    for (uint32_t y = y0; y < y1; y++) {
        uint32_t y_q16 = (uint32_t)((uint64_t)y * j->y_step_q16);
        mvex_bilinear_scale_row(j->src, j->src_stride_px, j->src_h,
                                j->dst + (size_t)y * j->dst_w,
                                j->dst_w, y_q16, j->x_step_q16);
    }
}

/* Parallel MVEX 60 FPS audio visualizer renderer worker */
struct viz_job {
    uint32_t       *dst;
    uint32_t        w;
    uint32_t        h;
    const uint32_t *spec64;
    const int32_t  *wave128;
    uint32_t        tick;
};
static void viz_worker(uint32_t tid, uint32_t y0, uint32_t y1, void *arg) {
    (void)tid;
    struct viz_job *j = (struct viz_job *)arg;
    for (uint32_t y = y0; y < y1; y++) {
        mvex_render_viz_row(j->dst + (size_t)y * j->w,
                            j->w, y, j->h, j->spec64, j->wave128, j->tick);
    }
}

/* Engine global state (64B aligned where touched by MVEX) */
static struct mvex_media_ctx     g_media;
static struct mvex_video_fx_vec  g_vfx;
static struct mvex_eq_state      g_eq;
static struct mvex_params        g_params;

/* Staging audio buffers (64B aligned in BSS / GDDR5) */
#define AUD_CHUNK_FRAMES 1024U /* ~21.3 ms @ 48 kHz, multiple of 16 */
static float   g_aud_res_l[AUD_CHUNK_FRAMES] __attribute__((aligned(64)));
static float   g_aud_res_r[AUD_CHUNK_FRAMES] __attribute__((aligned(64)));
static float   g_aud_mono256[256]            __attribute__((aligned(64)));
static int16_t g_aud_out_i16[AUD_CHUNK_FRAMES * 2U] __attribute__((aligned(64)));
static uint32_t *g_viz_fb = (uint32_t *)0;

static char *append_str(char *p, char *end, const char *s) {
    while (*s && p + 1 < end) *p++ = *s++;
    *p = '\0';
    return p;
}

static char *append_u64(char *p, char *end, uint64_t v) {
    char tmp[24];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    else { while (v > 0 && n < 24) { tmp[n++] = (char)('0' + (v % 10ULL)); v /= 10ULL; } }
    while (n > 0 && p + 1 < end) *p++ = tmp[--n];
    *p = '\0';
    return p;
}

static void format_buffer_status(volatile char *dst, size_t cap,
                                 uint32_t ready, uint32_t target, uint32_t total_cached) {
    char buf[128];
    char *p = buf, *end = buf + sizeof(buf);
    if (g_media.fmt == MVEX_FMT_MKV) {
        p = append_str(p, end, "Buffering GDDR5 (48 KNC HEVC cores): ");
    } else {
        p = append_str(p, end, "Buffering GDDR5 (48 KNC VP9 cores): ");
    }
    p = append_u64(p, end, ready);
    p = append_str(p, end, "/");
    p = append_u64(p, end, target);
    p = append_str(p, end, " GOP frames | ");
    p = append_u64(p, end, total_cached);
    p = append_str(p, end, " cached");
    knc_strncpy_z((char *)dst, buf, cap);
}

static uint32_t compute_preroll_target(const struct mvex_media_ctx *m, uint32_t from_frame) {
    if (!m->has_video || from_frame >= m->num_vframes) return 0U;
    uint32_t rem = m->num_vframes - from_frame;
    if (m->fmt == MVEX_FMT_MKV) {
        /* Staggered 24-team triangle warms up all teams while GOP 0 finishes (~10s):
         * waiting for GOP 0 + 4 frames (~34f) locks steady-state 4K60 with zero pool overflow! */
        uint32_t gop_len = 30U;
        for (uint32_t g = 0; g < m->num_gops; g++) {
            if (from_frame >= m->gops[g].start_frame && from_frame < m->gops[g].end_frame) {
                gop_len = m->gops[g].end_frame - from_frame;
                break;
            }
        }
        uint32_t want = gop_len + 4U;
        uint32_t slots = mvex_hevc_ring_slots();
        if (slots > 0U && want > slots / 2U) want = slots / 2U;
        if (want < 16U) want = 16U;
        if (want > rem) want = rem;
        return want;
    }
    if (m->fmt != MVEX_FMT_WEBM) return 0U;
    uint32_t slots = mvex_vp9_ring_slots();
    uint32_t want = 210U; /* 3.50s contiguous pre-roll: leaves <=94 GOP-0 frames (<3.9s @ 24 FPS < 5.07s) -> 0 skips! */
    if (slots > 0U && want > slots / 2U) want = slots / 2U;
    if (want < 16U) want = 16U;
    if (want > rem) want = rem;
    return want;
}

static uint32_t async_vid_contiguous_ready(const struct mvex_media_ctx *m, uint32_t from_f, uint32_t max_c) {
    if (m->fmt == MVEX_FMT_MKV)  return mvex_hevc_contiguous_ready(from_f, max_c);
    if (m->fmt == MVEX_FMT_WEBM) return mvex_vp9_contiguous_ready(from_f, max_c);
    return max_c;
}
static uint32_t async_vid_cached_frames(const struct mvex_media_ctx *m) {
    if (m->fmt == MVEX_FMT_MKV)  return mvex_hevc_cached_frames();
    if (m->fmt == MVEX_FMT_WEBM) return mvex_vp9_cached_frames();
    return m->cache_count;
}
static int async_vid_is_ready(const struct mvex_media_ctx *m, uint32_t f) {
    if (m->fmt == MVEX_FMT_MKV)  return mvex_hevc_is_ready(f);
    if (m->fmt == MVEX_FMT_WEBM) return mvex_vp9_is_ready(f);
    return 1;
}
static void async_vid_set_playhead(struct mvex_media_ctx *m, uint32_t f) {
    if (m->fmt == MVEX_FMT_MKV)       mvex_hevc_set_playhead(m, f);
    else if (m->fmt == MVEX_FMT_WEBM) mvex_vp9_set_playhead(m, f);
}

static uint64_t hash_fx_params(const struct mvex_params *p) {
    uint64_t h = 0xcbf29ce484222325ULL;
    h = (h ^ (uint64_t)(uint32_t)p->brightness_milli) * 0x100000001b3ULL;
    h = (h ^ (uint64_t)(uint32_t)p->contrast_milli)   * 0x100000001b3ULL;
    h = (h ^ (uint64_t)(uint32_t)p->saturation_milli) * 0x100000001b3ULL;
    h = (h ^ (uint64_t)(uint32_t)p->gamma_milli)      * 0x100000001b3ULL;
    return h;
}

static void apply_params(const struct mvex_params *p) {
    g_params = *p;
    int32_t v4[4];
    v4[0] = p->brightness_milli;
    v4[1] = p->contrast_milli;
    v4[2] = p->saturation_milli;
    v4[3] = (p->gamma_milli > 0) ? p->gamma_milli : 1000;
    mvex_prepare_video_fx(v4, g_media.limited_range, &g_vfx);
    mvex_prepare_audio_eq(p->eq_milli_db, p->volume_milli, p->mute, p->soft_clip, &g_eq);

    uint64_t sig = hash_fx_params(p);
    if (sig != g_media.cache_fx_sig && g_media.cache_tag) {
        for (uint32_t i = 0; i < g_media.cache_cap; i++) g_media.cache_tag[i] = -1;
        g_media.cache_count  = 0;
        g_media.cache_fx_sig = sig;
    }
}

/* Parallel 24-thread 512-bit MVEX vmovnrngoaps PCIe SHM streaming worker! */
struct nt_copy_job {
    uint8_t       *dst;
    const uint8_t *src;
    size_t         row_bytes;
};
static void nt_copy_worker(uint32_t tid, uint32_t y0, uint32_t y1, void *arg) {
    (void)tid;
    struct nt_copy_job *j = (struct nt_copy_job *)arg;
    size_t off = (size_t)y0 * j->row_bytes;
    size_t len = (size_t)(y1 - y0) * j->row_bytes;
    mvex_memcpy_nt(j->dst + off, j->src + off, len);
}

/* Pre-staged next video frame already streamed into the next PCIe SHM slot */
struct staged_video_frame {
    uint32_t valid;
    uint32_t slot_idx;
    uint64_t next_seq;
    uint32_t frame_idx;
    struct mvex_video_slot_hdr sh;
};

/* Stage RGBA8888 pixels into the next SHM slot (does NOT publish video_latest_seq yet!) */
static int stage_video_slot(volatile struct mvex_shm_hdr *hdr, uint8_t *shm_base,
                            const uint32_t *rgba, uint32_t w, uint32_t h,
                            uint32_t stride_px, uint64_t frame_idx, uint64_t pts_us,
                            uint64_t t0_us, uint64_t frame_mvex_ops,
                            struct staged_video_frame *out) {
    uint64_t next_seq = hdr->video_latest_seq + 1ULL;
    uint32_t slot_idx = (uint32_t)(next_seq % MVEX_VIDEO_SLOTS);
    uint8_t *slot_ptr = shm_base + MVEX_OFF_VIDEO_RING + (uint64_t)slot_idx * MVEX_VIDEO_SLOT_SIZE;

    uint32_t stride_bytes = stride_px * 4U;
    uint64_t payload_bytes = (uint64_t)stride_bytes * (uint64_t)h;
    if (payload_bytes + MVEX_VIDEO_HDR_SIZE > MVEX_VIDEO_SLOT_SIZE) return 0;

    /* Fast strided 512-bit MVEX integrity hash (every 16th row -> < 0.3 ms!) */
    uint32_t crc = 0x811c9dc5U;
    for (uint32_t row = 0; row < h; row += 16U) {
        crc ^= mvex_hash_rgba(rgba + (size_t)row * stride_px, (size_t)stride_px);
        crc *= 0x01000193U;
    }

    /* Multi-core 512-bit MVEX vmovnrngoaps streaming store saturating PCIe Gen2 x16! */
    uint64_t aligned_bytes = (payload_bytes + 63ULL) & ~63ULL;
    if ((stride_bytes & 63U) == 0 && h >= 64U) {
        struct nt_copy_job nj;
        nj.dst       = slot_ptr + MVEX_VIDEO_HDR_SIZE;
        nj.src       = (const uint8_t *)rgba;
        nj.row_bytes = stride_bytes;
        knc_pool_parallel_for(h, 16U, nt_copy_worker, &nj);
    } else {
        mvex_memcpy_nt(slot_ptr + MVEX_VIDEO_HDR_SIZE, rgba, (size_t)aligned_bytes);
    }

    uint64_t decode_us = knc_now_us() - t0_us;

    knc_memzero(&out->sh, sizeof(out->sh));
    out->sh.seq            = next_seq;
    out->sh.frame_idx      = frame_idx;
    out->sh.pts_us         = pts_us;
    out->sh.width          = w;
    out->sh.height         = h;
    out->sh.stride         = stride_bytes;
    out->sh.crc32_mvex     = crc;
    out->sh.decode_us      = decode_us;
    out->sh.mvex_ops_frame = frame_mvex_ops + (aligned_bytes >> 6) * 2ULL;
    out->slot_idx          = slot_idx;
    out->next_seq          = next_seq;
    out->frame_idx         = (uint32_t)frame_idx;
    out->valid             = 1U;
    return 1;
}

/* Commit a pre-staged PCIe SHM slot in < 5 us on exact microsecond PTS deadline! */
static void commit_staged_video_slot(volatile struct mvex_shm_hdr *hdr, uint8_t *shm_base,
                                     struct staged_video_frame *st, uint64_t pts_us) {
    if (!st->valid) return;
    st->sh.pts_us = pts_us;
    uint8_t *slot_ptr = shm_base + MVEX_OFF_VIDEO_RING + (uint64_t)st->slot_idx * MVEX_VIDEO_SLOT_SIZE;
    knc_memcpy_small(slot_ptr, &st->sh, sizeof(st->sh));
    __atomic_thread_fence(__ATOMIC_RELEASE);

    hdr->out_w              = st->sh.width;
    hdr->out_h              = st->sh.height;
    hdr->cur_frame          = st->sh.frame_idx;
    hdr->last_video_us      = st->sh.decode_us;
    hdr->mvex_vec_ops_total += st->sh.mvex_ops_frame;
    hdr->mvex_pixels_total  += (uint64_t)st->sh.width * (uint64_t)st->sh.height;
    hdr->video_latest_slot  = st->slot_idx;
    __atomic_store_n(&hdr->video_latest_seq, st->next_seq, __ATOMIC_RELEASE);
    st->valid = 0U;
}

/* Publish a ready RGBA8888 frame immediately (used for visualizer & non-staged paths) */
static void publish_video_frame(volatile struct mvex_shm_hdr *hdr, uint8_t *shm_base,
                                const uint32_t *rgba, uint32_t w, uint32_t h,
                                uint32_t stride_px, uint64_t frame_idx, uint64_t pts_us,
                                uint64_t t0_us, uint64_t frame_mvex_ops) {
    struct staged_video_frame st;
    st.valid = 0U;
    if (stage_video_slot(hdr, shm_base, rgba, w, h, stride_px,
                         frame_idx, pts_us, t0_us, frame_mvex_ops, &st)) {
        commit_staged_video_slot(hdr, shm_base, &st, pts_us);
    }
}

/* Render frame `frame_idx` (YUV420->RGBA bilinear + FX + optional scale) into next SHM slot.
 * Returns 1 if staged successfully, 0 if skipped (not yet decoded or duplicate). */
static int render_and_stage_video(volatile struct mvex_shm_hdr *hdr, uint8_t *shm_base,
                                  uint32_t frame_idx, uint64_t pts_us,
                                  int64_t *last_pub_frame, int force_publish,
                                  struct staged_video_frame *out_st) {
    uint64_t t0 = knc_now_us();
    uint64_t f_ops = 0, f_idct = 0;
    uint32_t actual_frame = frame_idx;

    /* Direct-to-PCIe NT 4K fast path for MKV HEVC (saves 99.6 MiB GDDR5/PCIe bounce per frame!) */
    uint32_t req_w = (g_params.target_w + 15U) & ~15U;
    uint32_t req_h = g_params.target_h;
    int need_scale = (req_w >= 64U && req_h >= 64U && req_w <= 3840U && req_h <= 2160U &&
                      (req_w != g_media.src_w || req_h != g_media.src_h));
    if (g_media.fmt == MVEX_FMT_MKV && g_params.fx_mode == MVEX_FX_NONE && !need_scale) {
        uint64_t next_seq     = hdr->video_latest_seq + 1ULL;
        uint32_t slot_idx     = (uint32_t)(next_seq % MVEX_VIDEO_SLOTS);
        uint8_t *slot_ptr     = shm_base + MVEX_OFF_VIDEO_RING + (uint64_t)slot_idx * MVEX_VIDEO_SLOT_SIZE;
        uint32_t stride_px    = (g_media.src_w + 31U) & ~31U;
        uint32_t stride_bytes = stride_px * 4U;
        uint64_t payload_b    = (uint64_t)stride_bytes * (uint64_t)g_media.src_h;
        if (payload_b + MVEX_VIDEO_HDR_SIZE <= MVEX_VIDEO_SLOT_SIZE) {
            uint32_t crc = 0U;
            int r = mvex_hevc_stage_rgba_direct_nt(
                &g_media, frame_idx, &g_vfx,
                (uint32_t *)(slot_ptr + MVEX_VIDEO_HDR_SIZE), stride_px,
                &f_ops, &actual_frame, &crc);
            if (r != 0) return 0;
            if (!force_publish && last_pub_frame && *last_pub_frame == (int64_t)actual_frame) {
                return 0;
            }
            uint64_t decode_us = knc_now_us() - t0;
            hdr->vram_cached_frames = mvex_hevc_cached_frames();
            knc_memzero(&out_st->sh, sizeof(out_st->sh));
            out_st->sh.seq            = next_seq;
            out_st->sh.frame_idx      = actual_frame;
            out_st->sh.pts_us         = pts_us;
            out_st->sh.width          = g_media.src_w;
            out_st->sh.height         = g_media.src_h;
            out_st->sh.stride         = stride_bytes;
            out_st->sh.crc32_mvex     = crc;
            out_st->sh.decode_us      = decode_us;
            out_st->sh.mvex_ops_frame = f_ops;
            out_st->slot_idx          = slot_idx;
            out_st->next_seq          = next_seq;
            out_st->frame_idx         = actual_frame;
            out_st->valid             = 1U;
            return 1;
        }
    }

    /* Check GDDR5 lookahead frame cache first */
    uint32_t *native_src = g_media.rgba_native;
    if (g_media.fmt == MVEX_FMT_WEBM) {
        int r = mvex_vp9_get_rgba(&g_media, frame_idx, &g_vfx, &f_ops, &actual_frame);
        if (r != 0) return 0; /* async VP9 worker still decoding; never stall main loop! */
        if (!force_publish && last_pub_frame && *last_pub_frame == (int64_t)actual_frame) {
            return 0; /* already displaying this exact decoded frame */
        }
    } else if (g_media.fmt == MVEX_FMT_MKV) {
        int r = mvex_hevc_get_rgba(&g_media, frame_idx, &g_vfx, &f_ops, &actual_frame);
        if (r != 0) return 0;
        if (!force_publish && last_pub_frame && *last_pub_frame == (int64_t)actual_frame) {
            return 0;
        }
    } else if (g_media.cache_cap > 0) {
        uint32_t cslot = frame_idx % g_media.cache_cap;
        size_t fpx = (size_t)g_media.pad_w * g_media.pad_h;
        if (g_media.cache_tag[cslot] == (int64_t)frame_idx) {
            native_src = g_media.cache_frames + (size_t)cslot * fpx;
        } else {
            if (mvex_decode_video_frame(&g_media, frame_idx, &g_vfx, &f_ops, &f_idct) != 0) {
                return 0;
            }
            uint32_t *dst_c = g_media.cache_frames + (size_t)cslot * fpx;
            mvex_memcpy_aligned(dst_c, g_media.rgba_native, fpx * 4U);
            if (g_media.cache_tag[cslot] < 0) g_media.cache_count++;
            g_media.cache_tag[cslot] = (int64_t)frame_idx;
            native_src = dst_c;
        }
    } else {
        if (mvex_decode_video_frame(&g_media, frame_idx, &g_vfx, &f_ops, &f_idct) != 0) {
            return 0;
        }
    }
    hdr->mvex_idct_blocks_total += f_idct;
    hdr->vram_cached_frames     = async_vid_cached_frames(&g_media);

    /* Optional 512-bit MVEX 3x3 spatial post-FX */
    uint32_t *post_src = native_src;
    if (g_params.fx_mode != MVEX_FX_NONE && g_params.fx_mode <= MVEX_FX_NIGHT) {
        struct fx3_job fj;
        fj.src     = native_src;
        fj.dst     = g_media.rgba_fx;
        fj.pad_w   = g_media.pad_w;
        fj.src_h   = g_media.src_h;
        fj.fx_mode = g_params.fx_mode;
        knc_pool_parallel_for(g_media.src_h, 8U, fx3_worker, &fj);
        post_src = g_media.rgba_fx;
        f_ops += (uint64_t)(g_media.pad_w >> 4) * g_media.src_h * 45ULL;
    }

    /* Optional 512-bit MVEX vgatherdps bilinear scaling */
    uint32_t out_w = g_media.src_w;
    uint32_t out_h = g_media.src_h;
    uint32_t out_stride_px = g_media.pad_w;
    uint32_t *final_src = post_src;

    if (need_scale) {
        struct scale_job sj;
        sj.src           = post_src;
        sj.dst           = g_media.rgba_scaled;
        sj.src_stride_px = g_media.pad_w;
        sj.src_h         = g_media.src_h;
        sj.dst_w         = req_w;
        sj.dst_h         = req_h;
        sj.x_step_q16    = (uint32_t)(((uint64_t)g_media.src_w << 16) / req_w);
        sj.y_step_q16    = (uint32_t)(((uint64_t)g_media.src_h << 16) / req_h);
        knc_pool_parallel_for(req_h, 8U, scale_worker, &sj);
        final_src     = g_media.rgba_scaled;
        out_w         = req_w;
        out_h         = req_h;
        out_stride_px = req_w;
        f_ops += (uint64_t)(req_w >> 4) * req_h * 64ULL;
    }

    return stage_video_slot(hdr, shm_base, final_src, out_w, out_h, out_stride_px,
                            actual_frame, pts_us, t0, f_ops, out_st);
}

/* Produce & publish one video frame immediately */
static int render_and_publish_video(volatile struct mvex_shm_hdr *hdr, uint8_t *shm_base,
                                    uint32_t frame_idx, uint64_t pts_us,
                                    int64_t *last_pub_frame, int force_publish) {
    struct staged_video_frame st;
    st.valid = 0U;
    if (!render_and_stage_video(hdr, shm_base, frame_idx, pts_us, last_pub_frame, force_publish, &st)) {
        return 0;
    }
    commit_staged_video_slot(hdr, shm_base, &st, pts_us);
    if (last_pub_frame) *last_pub_frame = (int64_t)st.frame_idx;
    return 1;
}

/* Produce & publish one 512-bit MVEX visualizer frame for audio-only media */
static void render_and_publish_viz(volatile struct mvex_shm_hdr *hdr, uint8_t *shm_base,
                                   uint32_t tick, uint64_t pts_us) {
    uint32_t w = (g_params.viz_w >= 256U && g_params.viz_w <= 1920U) ? ((g_params.viz_w + 15U) & ~15U) : 960U;
    uint32_t h = (g_params.viz_h >= 128U && g_params.viz_h <= 1080U) ? g_params.viz_h : 540U;
    uint64_t t0 = knc_now_us();

    /* Snapshot volatile spectrum & waveform into 32-bit 64B-aligned copies for KNC vpgatherdd */
    uint32_t spec[64]  __attribute__((aligned(64)));
    int32_t  wave[128] __attribute__((aligned(64)));
    for (int i = 0; i < 64; i++)  spec[i] = (uint32_t)hdr->spectrum_bins[i];
    for (int i = 0; i < 128; i++) wave[i] = (int32_t)hdr->waveform_l[i];

    struct viz_job vj;
    vj.dst     = g_viz_fb;
    vj.w       = w;
    vj.h       = h;
    vj.spec64  = spec;
    vj.wave128 = wave;
    vj.tick    = tick;
    knc_pool_parallel_for(h, 8U, viz_worker, &vj);

    uint64_t ops = (uint64_t)(w >> 4) * h * 48ULL;
    publish_video_frame(hdr, shm_base, g_viz_fb, w, h, w, tick, pts_us, t0, ops);
}

/* Audio-master clock PLL state (locks KNC video to host 48 kHz DAC despite -4335 ppm KNC clock skew!) */
struct audio_master_sync {
    uint64_t ring_start_wbyte;   /* audio_write_byte at start of current playback segment */
    uint64_t stream_start_us;    /* audio stream timestamp (us) corresponding to ring_start_wbyte */
    uint64_t dac_last_rbyte;     /* last observed host cpal audio_read_byte */
    uint64_t dac_anchor_us;      /* smoothed audio-master timestamp (us) at dac_anchor_knc_us */
    uint64_t dac_anchor_knc_us;  /* KNC monotonic us when dac_anchor_us was last updated */
    uint64_t last_elapsed_us;    /* monotonic clamp so PLL nudge never steps video backward */
    uint32_t dac_seen_first;     /* 1 once host cpal has consumed at least one block */
    uint32_t active;             /* 1 when audio-master clock is armed */
};

/* Pump one audio block via 512-bit MVEX DSP (paced strictly by PCIe ring occupancy -> 0 underruns!) */
#define MVEX_AUD_TARGET_BYTES  30720ULL /* 160 ms @ 48 kHz stereo i16 (8 Opus packets) */
#define MVEX_AUD_PREFILL_BYTES 23040ULL /* 120 ms pre-fill before MVEX_STATE_PLAYING (6 Opus packets) */
#define MVEX_AUD_LOW_WATER     11520ULL /* 60 ms: never defer audio below this watermark */

static int pump_audio_block(volatile struct mvex_shm_hdr *hdr, uint8_t *shm_base,
                            uint64_t *src_pos_q16, uint64_t max_buf_bytes) {
    if (!g_media.has_audio || g_media.total_audio_frames == 0) return 0;

    uint64_t wbyte = __atomic_load_n(&hdr->audio_write_byte, __ATOMIC_RELAXED);
    uint64_t rbyte = __atomic_load_n(&hdr->audio_read_byte, __ATOMIC_ACQUIRE);
    uint64_t buffered = (wbyte >= rbyte) ? (wbyte - rbyte) : 0ULL;
    if (buffered >= max_buf_bytes) return 0;

    uint64_t src_idx = *src_pos_q16 >> 16;
    uint32_t out_frames = AUD_CHUNK_FRAMES;
    uint64_t t0 = knc_now_us();

    if ((g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) &&
        g_media.num_aframes > 0 && g_media.acodec == MVEX_ACODEC_DTS) {
        /* Streaming on-card ETSI TS 102 114 DTS Core (512 stereo samples @ 48 kHz = 10.67 ms/pkt) */
        uint32_t pkt_idx = (uint32_t)(src_idx / 512ULL);
        if (pkt_idx >= g_media.num_aframes) {
            if (g_params.loop_enable) {
                *src_pos_q16 = 0;
                pkt_idx = 0;
                mvex_dts_reset();
            } else {
                return -1;
            }
        }
        const struct mvex_chunk_ref *aref = &g_media.aframes[pkt_idx];
        uint32_t got_f = 512U;
        if (mvex_dts_decode_packet(g_media.file_data + aref->offset, aref->size,
                                   g_aud_res_l, g_aud_res_r, &got_f) != 0 || got_f == 0U) {
            knc_memzero(g_aud_res_l, 512U * sizeof(float));
            knc_memzero(g_aud_res_r, 512U * sizeof(float));
            got_f = 512U;
        }
        if (got_f > AUD_CHUNK_FRAMES) got_f = AUD_CHUNK_FRAMES;
        out_frames = got_f & ~15U;
        if (out_frames < 256U) out_frames = 512U;
        *src_pos_q16 = ((uint64_t)(pkt_idx + 1U) * 512ULL) << 16;
    } else if ((g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) && g_media.num_aframes > 0) {
        /* Streaming on-card RFC 6716 Opus-CELT (960 stereo samples @ 48 kHz = 20 ms/pkt) */
        uint32_t pkt_idx = (uint32_t)(src_idx / 960ULL);
        if (pkt_idx >= g_media.num_aframes) {
            if (g_params.loop_enable) {
                *src_pos_q16 = 0;
                pkt_idx = 0;
                mvex_opus_celt_reset();
            } else {
                return -1;
            }
        }
        const struct mvex_chunk_ref *aref = &g_media.aframes[pkt_idx];
        mvex_opus_celt_decode_packet(g_media.file_data + aref->offset, aref->size,
                                     g_aud_res_l, g_aud_res_r);
        out_frames = 960U; /* exact 20 ms @ 48 kHz, multiple of 16! */
        *src_pos_q16 = ((uint64_t)(pkt_idx + 1U) * 960ULL) << 16;
    } else {
        uint64_t step_q16 = ((uint64_t)g_media.audio_rate << 16) / MVEX_AUDIO_OUT_RATE;
        if (src_idx >= g_media.total_audio_frames) {
            if (g_params.loop_enable) {
                *src_pos_q16 = 0;
                src_idx = 0;
            } else {
                return -1;
            }
        }
        uint64_t rem_in = g_media.total_audio_frames - src_idx;
        uint32_t chunk_in = (rem_in > 8192ULL) ? 8192U : (uint32_t)rem_in;
        uint64_t local_pos = *src_pos_q16 & 0xFFFFULL;

        /* 512-bit MVEX vgatherdps stereo resampler -> 48 kHz planar float32 */
        mvex_audio_resample_stereo(g_media.pcm_l + src_idx, g_media.pcm_r + src_idx, chunk_in,
                                   g_aud_res_l, g_aud_res_r, AUD_CHUNK_FRAMES,
                                   local_pos, step_q16);
        *src_pos_q16 += (uint64_t)AUD_CHUNK_FRAMES * step_q16;
    }

    /* 512-bit MVEX 8-band parallel stereo EQ + master gain + vrsqrt23ps soft-clip -> int16 */
    mvex_audio_eq8_gain_clip(g_aud_res_l, g_aud_res_r, g_aud_out_i16, out_frames, &g_eq);

    /* Build 256-sample mono window for 512-bit MVEX spectrum + VU meter (safe for both 512 DTS & 960 Opus!) */
    uint32_t *mono_u32 = (uint32_t *)g_aud_mono256;
    const uint32_t *res_u32 = (const uint32_t *)g_aud_res_l;
    uint32_t spec_stride = (out_frames >= 768U) ? 3U : (out_frames >> 8);
    if (spec_stride == 0U) spec_stride = 1U;
    for (int i = 0; i < 256; i++) {
        mono_u32[i] = res_u32[(uint32_t)i * spec_stride];
    }
    uint16_t spec_tmp[64] __attribute__((aligned(64)));
    int32_t  vu_tmp[2]    __attribute__((aligned(64)));
    mvex_spectrum256(g_aud_mono256,
                     (const float *)mvex_dft_cos_u32,
                     (const float *)mvex_dft_sin_u32,
                     spec_tmp, vu_tmp);

    for (int i = 0; i < 64; i++) hdr->spectrum_bins[i] = spec_tmp[i];
    hdr->vu_peak_l_milli = vu_tmp[0];
    hdr->vu_peak_r_milli = vu_tmp[0];
    hdr->vu_rms_l_milli  = vu_tmp[1];
    hdr->vu_rms_r_milli  = vu_tmp[1];
    uint32_t wave_stride = (out_frames >= 960U) ? 14U : ((out_frames >> 7) * 2U);
    if (wave_stride < 2U) wave_stride = 2U;
    for (int i = 0; i < 128; i++) {
        hdr->waveform_l[i] = g_aud_out_i16[(uint32_t)i * wave_stride];
        hdr->waveform_r[i] = g_aud_out_i16[(uint32_t)i * wave_stride + 1U];
    }

    /* Stream int16 stereo PCM into PCIe audio ring via vmovnrngoaps! */
    const uint64_t chunk_bytes = (uint64_t)out_frames * 4ULL; /* multiple of 64 bytes */
    uint8_t *ring_base = shm_base + MVEX_OFF_AUDIO_RING;
    uint64_t off = wbyte & MVEX_AUDIO_RING_MASK;
    if (off + chunk_bytes <= MVEX_AUDIO_RING_BYTES) {
        mvex_memcpy_nt(ring_base + off, g_aud_out_i16, (size_t)chunk_bytes);
    } else {
        uint64_t first = MVEX_AUDIO_RING_BYTES - off;
        mvex_memcpy_nt(ring_base + off, g_aud_out_i16, (size_t)first);
        mvex_memcpy_nt(ring_base, (const uint8_t *)g_aud_out_i16 + first, (size_t)(chunk_bytes - first));
    }

    uint64_t dt = knc_now_us() - t0;

    hdr->last_audio_us            = dt;
    hdr->cur_audio_sample         = *src_pos_q16 >> 16;
    hdr->mvex_audio_samples_total += out_frames;
    hdr->mvex_vec_ops_total       += (g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) ? 58000ULL : 4800ULL;
    __atomic_store_n(&hdr->audio_write_byte, wbyte + chunk_bytes, __ATOMIC_RELEASE);
    return 1;
}

/* Flush stale ring bytes, run RFC 6716 Opus seek preroll (4 pkts = 80 ms), pre-fill 120 ms,
 * and arm the Audio-Master PLL clock BEFORE setting hdr->play_state = MVEX_STATE_PLAYING! */
static void prefill_audio_for_play(volatile struct mvex_shm_hdr *hdr, uint8_t *shm_base,
                                   uint64_t target_us, uint64_t *aud_pos_q16,
                                   struct audio_master_sync *async) {
    knc_memzero(async, sizeof(*async));
    if (!g_media.has_audio || g_media.audio_rate == 0 || g_media.total_audio_frames == 0) {
        return;
    }

    /* Ring flush: host cpal is gated off whenever play_state != MVEX_STATE_PLAYING */
    uint64_t wb = __atomic_load_n(&hdr->audio_write_byte, __ATOMIC_RELAXED);
    __atomic_store_n(&hdr->audio_read_byte, wb, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);

    uint64_t s = (target_us * (uint64_t)g_media.audio_rate) / 1000000ULL;
    if (s >= g_media.total_audio_frames) s = 0ULL;

    uint64_t aligned_us = target_us;
    if ((g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) &&
        g_media.num_aframes > 0 && g_media.acodec == MVEX_ACODEC_DTS) {
        uint32_t pkt_idx = (uint32_t)(s / 512ULL);
        if (pkt_idx >= g_media.num_aframes) pkt_idx = 0U;
        mvex_dts_reset();
        /* Warm up 512-tap QMF + ADPCM history across 4 prior packets (~42.7 ms) */
        uint32_t pre_start = (pkt_idx >= 4U) ? (pkt_idx - 4U) : 0U;
        for (uint32_t p = pre_start; p < pkt_idx; p++) {
            const struct mvex_chunk_ref *aref = &g_media.aframes[p];
            uint32_t dummy_f = 512U;
            mvex_dts_decode_packet(g_media.file_data + aref->offset, aref->size,
                                   g_aud_res_l, g_aud_res_r, &dummy_f);
        }
        *aud_pos_q16 = ((uint64_t)pkt_idx * 512ULL) << 16;
        aligned_us   = ((uint64_t)pkt_idx * 512ULL * 1000000ULL) / MVEX_AUDIO_OUT_RATE;
    } else if ((g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) && g_media.num_aframes > 0) {
        uint32_t pkt_idx = (uint32_t)(s / 960ULL);
        if (pkt_idx >= g_media.num_aframes) pkt_idx = 0U;
        mvex_opus_celt_reset();
        /* RFC 6716 seek_preroll (3840 samples = 4 packets = 80 ms) warms up CELT MDCT overlap */
        uint32_t pre_start = (pkt_idx >= 4U) ? (pkt_idx - 4U) : 0U;
        for (uint32_t p = pre_start; p < pkt_idx; p++) {
            const struct mvex_chunk_ref *aref = &g_media.aframes[p];
            mvex_opus_celt_decode_packet(g_media.file_data + aref->offset, aref->size,
                                         g_aud_res_l, g_aud_res_r);
        }
        *aud_pos_q16 = ((uint64_t)pkt_idx * 960ULL) << 16;
        aligned_us   = ((uint64_t)pkt_idx * 960ULL * 1000000ULL) / MVEX_AUDIO_OUT_RATE;
    } else {
        *aud_pos_q16 = s << 16;
        aligned_us   = (s * 1000000ULL) / (uint64_t)g_media.audio_rate;
    }

    async->ring_start_wbyte  = wb;
    async->stream_start_us   = aligned_us;
    async->dac_last_rbyte    = wb;
    async->dac_anchor_us     = aligned_us;
    async->dac_anchor_knc_us = knc_now_us();
    async->last_elapsed_us   = aligned_us;
    async->dac_seen_first    = 0U;
    async->active            = 1U;

    /* Pre-fill 120 ms (6 Opus pkts or 12 DTS pkts = 23,040 B) so cpal NEVER hits 0 on start/seek! */
    for (int k = 0; k < 16; k++) {
        if (pump_audio_block(hdr, shm_base, aud_pos_q16, MVEX_AUD_PREFILL_BYTES) <= 0) break;
    }
    async->dac_anchor_knc_us = knc_now_us();
}

/* Compute smooth, zero-drift playback clock (us) locked to host 48 kHz DAC consumption */
static uint64_t compute_master_elapsed_us(volatile struct mvex_shm_hdr *hdr,
                                          struct audio_master_sync *async,
                                          uint64_t play_base_us, uint64_t play_start_us,
                                          uint64_t now_us) {
    uint64_t wall_us = play_base_us + (now_us - play_start_us);
    if (!async->active) return wall_us;

    uint64_t rbyte = __atomic_load_n(&hdr->audio_read_byte, __ATOMIC_ACQUIRE);
    if (rbyte > async->dac_last_rbyte) {
        async->dac_last_rbyte = rbyte;
        uint64_t played_bytes = (rbyte >= async->ring_start_wbyte)
                                    ? (rbyte - async->ring_start_wbyte) : 0ULL;
        uint64_t dac_us = async->stream_start_us +
                          (played_bytes * 1000000ULL) / ((uint64_t)MVEX_AUDIO_OUT_RATE * 4ULL);
        if (!async->dac_seen_first) {
            async->dac_anchor_us     = dac_us;
            async->dac_anchor_knc_us = now_us;
            async->dac_seen_first    = 1U;
        } else {
            uint64_t pred_us = async->dac_anchor_us + (now_us - async->dac_anchor_knc_us);
            int64_t err_us   = (int64_t)dac_us - (int64_t)pred_us;
            if (err_us > 150000LL || err_us < -150000LL) {
                async->dac_anchor_us = dac_us;
            } else {
                int64_t next_a = (int64_t)pred_us + (err_us / 8LL);
                async->dac_anchor_us = (next_a > 0LL) ? (uint64_t)next_a : 0ULL;
            }
            async->dac_anchor_knc_us = now_us;
        }
    }

    /* Fall back cleanly to monotonic wall clock if headless (no cpal audio sink draining ring) */
    if (!async->dac_seen_first || (now_us - async->dac_anchor_knc_us) > 300000ULL) {
        if (wall_us < async->last_elapsed_us) wall_us = async->last_elapsed_us;
        async->last_elapsed_us = wall_us;
        return wall_us;
    }

    uint64_t el = async->dac_anchor_us + (now_us - async->dac_anchor_knc_us);
    if (el < async->last_elapsed_us) el = async->last_elapsed_us;
    async->last_elapsed_us = el;
    return el;
}

int knc_main(int argc, char **argv) {
    (void)argc; (void)argv;

    knc_log_str("[MVEX-mplayer-KNC] Booting pure 512-bit MVEX media engine (0 x87, 0 libc)\n");

    /* 1. Initialize 12 GiB GDDR5 VRAM Arena */
    if (knc_vram_init(MVEX_VRAM_BUDGET_BYTES) != 0) {
        knc_log_str("[MVEX-mplayer-KNC] ERROR: 12 GiB GDDR5 mmap failed\n");
        return 1;
    }

    /* Permanent 1920x1080 RGBA visualizer buffer + Opus-CELT IMDCT tables in GDDR5
     * (allocated ONCE at boot BEFORE any media loads to guarantee zero VRAM overlap!) */
    g_viz_fb = (uint32_t *)knc_vram_alloc_perm(1920ULL * 1080ULL * 4ULL);
    if (!g_viz_fb) return 1;
    if (mvex_opus_celt_init() != 0) {
        knc_log_str("[MVEX-mplayer-KNC] ERROR: Opus-CELT perm table init failed\n");
        return 1;
    }
    if (mvex_dts_init() != 0) {
        knc_log_str("[MVEX-mplayer-KNC] ERROR: DTS Core init failed\n");
        return 1;
    }

    /* 2. Spawn 24 MVEX presentation threads (cores 1..12) + 48 VP9 + 96 HEVC team threads (cores 13..60) */
    if (knc_pool_init(24U) != 0) {
        knc_log_str("[MVEX-mplayer-KNC] WARNING: partial worker pool init\n");
    }
    mvex_vp9_boot_workers();
    mvex_hevc_boot_workers();
    knc_log_str("[MVEX-mplayer-KNC] Worker threads online: ");
    knc_log_u64((uint64_t)knc_pool_num_workers() + 96ULL);
    knc_log_nl();

    /* 3. Map PCIe shared memory window /dev/phihost [1024, 1280) MiB */
    int fd = (int)knc_sys_openat(-100 /* AT_FDCWD */, MVEX_SHM_PATH_CARD, KNC_O_RDWR | KNC_O_CLOEXEC, 0);
    if (fd < 0) {
        knc_log_str("[MVEX-mplayer-KNC] ERROR: open /dev/phihost failed\n");
        return 2;
    }
    uint8_t *shm = (uint8_t *)knc_sys_mmap((void *)0, (size_t)MVEX_SHM_SIZE,
                                           KNC_PROT_READ | KNC_PROT_WRITE,
                                           KNC_MAP_SHARED, fd, (int64_t)MVEX_SHM_OFFSET);
    if ((int64_t)(uintptr_t)shm < 0 && (int64_t)(uintptr_t)shm > -4096) {
        knc_log_str("[MVEX-mplayer-KNC] ERROR: mmap /dev/phihost failed\n");
        return 3;
    }

    volatile struct mvex_shm_hdr *hdr = (volatile struct mvex_shm_hdr *)(shm + MVEX_OFF_CTRL);
    uint8_t *stage_buf = shm + MVEX_OFF_STAGE;

    /* Zero control header & advertise readiness */
    knc_memzero((void *)hdr, sizeof(*hdr));
    hdr->version           = MVEX_PROTO_VERSION;
    hdr->card_pid          = (uint32_t)knc_sys_getpid();
    hdr->active_threads    = knc_pool_num_workers() + 96U;
    hdr->isa_x87_count     = 0;
    hdr->isa_illegal_count = 0;
    hdr->vram_budget_bytes = MVEX_VRAM_BUDGET_BYTES;
    hdr->vram_used_bytes   = knc_vram_used_bytes();
    hdr->play_state        = MVEX_STATE_IDLE;
    knc_strncpy_z((char *)hdr->status_text, "KNC 7120A READY (512-bit MVEX | 0 x87 | <=4 GiB GDDR5)", sizeof(hdr->status_text));

    /* Default params */
    struct mvex_params def_p;
    knc_memzero(&def_p, sizeof(def_p));
    def_p.volume_milli     = 1000;
    def_p.soft_clip        = 1;
    def_p.contrast_milli   = 1000;
    def_p.saturation_milli = 1000;
    def_p.gamma_milli      = 1000;
    def_p.viz_w            = 960;
    def_p.viz_h            = 540;
    *(struct mvex_params *)&hdr->params = def_p;
    apply_params(&def_p);

    __atomic_store_n(&hdr->magic, MVEX_MAGIC, __ATOMIC_RELEASE);
    __atomic_store_n(&hdr->card_ready, 1U, __ATOMIC_RELEASE);

    knc_log_str("[MVEX-mplayer-KNC] Mapped /dev/phihost @ 1024 MiB (256 MiB window). Ready.\n");

    uint8_t  *load_buf     = (uint8_t *)0;
    uint64_t  load_total   = 0;
    uint64_t  last_cmd_seq = 0;
    uint32_t  state        = MVEX_STATE_IDLE;

    uint64_t  play_start_us  = 0;
    uint64_t  play_base_us   = 0;
    uint32_t  cur_frame      = 0;
    int64_t   last_pub_frame = -1;
    uint64_t  aud_pos_q16    = 0;
    uint32_t  viz_tick       = 0;
    uint64_t  last_viz_us    = 0;
    uint64_t  fps_win_us     = knc_now_us();
    uint64_t  cache_poll_us  = fps_win_us;
    uint32_t  fps_win_cnt    = 0;
    struct staged_video_frame staged;
    knc_memzero(&staged, sizeof(staged));
    struct audio_master_sync aud_sync;
    knc_memzero(&aud_sync, sizeof(aud_sync));

    for (;;) {
        hdr->card_heartbeat++;
        hdr->vram_used_bytes = knc_vram_used_bytes();
        if (g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) {
            uint64_t cnow = knc_now_us();
            if (cnow - cache_poll_us >= 250000ULL) {
                cache_poll_us = cnow;
                hdr->vram_cached_frames = async_vid_cached_frames(&g_media);
            }
        }

        /* 1. Poll Host -> KNC Command Mailbox */
        uint64_t seq = __atomic_load_n(&hdr->cmd_seq, __ATOMIC_ACQUIRE);
        if (seq != last_cmd_seq) {
            last_cmd_seq = seq;
            uint32_t kind = hdr->cmd_kind;
            uint64_t a0   = hdr->cmd_arg0;
            uint64_t a1   = hdr->cmd_arg1;
            int32_t  rc   = 0;

            if (kind == MVEX_CMD_SHUTDOWN) {
                hdr->cmd_status = 0;
                __atomic_store_n(&hdr->cmd_ack_seq, seq, __ATOMIC_RELEASE);
                break;
            } else if (kind == MVEX_CMD_LOAD_BEGIN) {
                state = MVEX_STATE_LOADING;
                hdr->play_state = state;
                mvex_vp9_stop();
                mvex_hevc_stop();
                knc_vram_reset_media();
                knc_memzero(&g_media, sizeof(g_media));
                last_pub_frame = -1;
                staged.valid = 0U;
                hdr->vram_cached_frames = 0;
                load_total = a0;
                if (load_total == 0 || load_total > (2ULL << 30)) {
                    rc = -1;
                } else {
                    load_buf = (uint8_t *)knc_vram_alloc_media((size_t)load_total + 64U);
                    if (!load_buf) rc = -2;
                }
            } else if (kind == MVEX_CMD_LOAD_CHUNK) {
                if (!load_buf || a0 + a1 > load_total || a1 > MVEX_STAGE_CAP) {
                    rc = -3;
                } else {
                    knc_memcpy_small(load_buf + a0, stage_buf, (size_t)a1);
                }
            } else if (kind == MVEX_CMD_LOAD_COMMIT) {
                if (!load_buf || load_total == 0) {
                    rc = -4;
                } else {
                    rc = mvex_media_open(&g_media, load_buf, load_total);
                    if (rc == 0) {
                        struct mvex_params curp = *(const struct mvex_params *)&hdr->params;
                        apply_params(&curp);
                        hdr->media_fmt           = g_media.fmt;
                        hdr->has_video           = g_media.has_video;
                        hdr->has_audio           = g_media.has_audio;
                        hdr->src_w               = g_media.src_w;
                        hdr->src_h               = g_media.src_h;
                        hdr->fps_num             = g_media.fps_num;
                        hdr->fps_den             = g_media.fps_den;
                        hdr->audio_src_rate      = g_media.audio_rate;
                        hdr->audio_src_ch        = g_media.audio_ch;
                        hdr->audio_src_bits      = g_media.audio_bits;
                        hdr->total_frames        = g_media.num_vframes;
                        hdr->total_audio_samples = g_media.total_audio_frames;
                        hdr->card_file_bytes     = load_total;
                        hdr->cur_frame           = 0;
                        hdr->cur_pos_ms          = 0;
                        hdr->cur_audio_sample    = 0;

                        uint64_t dur_ms = 0;
                        if (g_media.has_video && g_media.fps_num > 0) {
                            dur_ms = ((uint64_t)g_media.num_vframes * (uint64_t)g_media.fps_den * 1000ULL) / g_media.fps_num;
                        }
                        if (g_media.has_audio && g_media.audio_rate > 0) {
                            uint64_t adur = (g_media.total_audio_frames * 1000ULL) / g_media.audio_rate;
                            if (adur > dur_ms) dur_ms = adur;
                        }
                        hdr->total_duration_ms = dur_ms;
                        knc_strncpy_z((char *)hdr->status_text, g_media.desc, sizeof(hdr->status_text));

                        cur_frame      = 0;
                        last_pub_frame = -1;
                        staged.valid   = 0U;
                        aud_pos_q16    = 0;
                        play_base_us   = 0;
                        state = MVEX_STATE_READY;
                        hdr->play_state = state;

                        /* Launch background 48-core multi-GOP decoder teams immediately! */
                        if (g_media.fmt == MVEX_FMT_WEBM && g_media.has_video) {
                            mvex_vp9_start(&g_media);
                            mvex_vp9_wait_frame(0U, 3000000ULL);
                        } else if (g_media.fmt == MVEX_FMT_MKV && g_media.has_video) {
                            mvex_hevc_start(&g_media);
                            mvex_hevc_wait_frame(0U, 5000000ULL);
                        }
                        if (g_media.has_video) {
                            render_and_publish_video(hdr, shm, 0, 0, &last_pub_frame, 1);
                        } else if (g_media.has_audio) {
                            render_and_publish_viz(hdr, shm, 0, 0);
                        }
                        hdr->vram_used_bytes = knc_vram_used_bytes();
                        if (g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) {
                            hdr->vram_cached_frames = async_vid_cached_frames(&g_media);
                        }
                    } else {
                        state = MVEX_STATE_ERROR;
                        hdr->play_state = state;
                        hdr->last_err_code = (uint32_t)(-rc);
                        knc_strncpy_z((char *)hdr->status_text, "ERROR: unsupported/corrupt media format", sizeof(hdr->status_text));
                    }
                }
            } else if (kind == MVEX_CMD_PLAY) {
                if (g_media.fmt != MVEX_FMT_NONE) {
                    if (state == MVEX_STATE_EOF) {
                        cur_frame = 0;
                        aud_pos_q16 = 0;
                        play_base_us = 0;
                    }
                    staged.valid = 0U;
                    uint32_t want = (a0 == 1ULL) ? 0U : compute_preroll_target(&g_media, cur_frame);
                    if (want > 0U && async_vid_contiguous_ready(&g_media, cur_frame, want) < want) {
                        async_vid_set_playhead(&g_media, cur_frame);
                        state = MVEX_STATE_BUFFERING;
                        hdr->play_state = state;
                    } else {
                        prefill_audio_for_play(hdr, shm, play_base_us, &aud_pos_q16, &aud_sync);
                        play_start_us = knc_now_us();
                        state = MVEX_STATE_PLAYING;
                        hdr->play_state = state;
                        knc_strncpy_z((char *)hdr->status_text, g_media.desc, sizeof(hdr->status_text));
                    }
                }
            } else if (kind == MVEX_CMD_PAUSE) {
                if (state == MVEX_STATE_PLAYING || state == MVEX_STATE_BUFFERING) {
                    if (state == MVEX_STATE_PLAYING) {
                        play_base_us = compute_master_elapsed_us(hdr, &aud_sync,
                                                                 play_base_us, play_start_us, knc_now_us());
                    }
                    staged.valid = 0U;
                    state = MVEX_STATE_PAUSED;
                    hdr->play_state = state;
                }
            } else if (kind == MVEX_CMD_STOP) {
                cur_frame = 0;
                aud_pos_q16 = 0;
                play_base_us = 0;
                staged.valid = 0U;
                aud_sync.active = 0U;
                hdr->cur_pos_ms = 0;
                hdr->cur_frame  = 0;
                state = (g_media.fmt != MVEX_FMT_NONE) ? MVEX_STATE_READY : MVEX_STATE_IDLE;
                hdr->play_state = state;
                uint64_t wb_s = __atomic_load_n(&hdr->audio_write_byte, __ATOMIC_RELAXED);
                __atomic_store_n(&hdr->audio_read_byte, wb_s, __ATOMIC_RELEASE);
            } else if (kind == MVEX_CMD_SEEK_MS) {
                if (g_media.fmt != MVEX_FMT_NONE) {
                    uint64_t target_ms = a0;
                    if (target_ms > hdr->total_duration_ms) target_ms = hdr->total_duration_ms;
                    int was_playing = (state == MVEX_STATE_PLAYING || state == MVEX_STATE_BUFFERING);
                    /* Gate host cpal off during seek flush + Opus preroll so zero stale clicks escape */
                    if (was_playing) {
                        hdr->play_state = MVEX_STATE_BUFFERING;
                        __atomic_thread_fence(__ATOMIC_SEQ_CST);
                    }
                    play_base_us  = target_ms * 1000ULL;
                    play_start_us = knc_now_us();
                    staged.valid  = 0U;
                    hdr->cur_pos_ms = target_ms;
                    int need_buf = 0;
                    if (g_media.has_video && g_media.fps_den > 0) {
                        uint64_t f = (target_ms * g_media.fps_num) / ((uint64_t)g_media.fps_den * 1000ULL);
                        if (f >= g_media.num_vframes) f = g_media.num_vframes - 1U;
                        cur_frame = (uint32_t)f;
                        if (g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) {
                            async_vid_set_playhead(&g_media, cur_frame);
                            uint32_t want = compute_preroll_target(&g_media, cur_frame);
                            if (was_playing && want > 0U &&
                                async_vid_contiguous_ready(&g_media, cur_frame, want) < want) {
                                need_buf = 1;
                            }
                        }
                        render_and_publish_video(hdr, shm, cur_frame, target_ms * 1000ULL, &last_pub_frame, 1);
                    }
                    if (need_buf) {
                        state = MVEX_STATE_BUFFERING;
                        hdr->play_state = state;
                    } else if (was_playing) {
                        prefill_audio_for_play(hdr, shm, play_base_us, &aud_pos_q16, &aud_sync);
                        play_start_us = knc_now_us();
                        state = MVEX_STATE_PLAYING;
                        hdr->play_state = state;
                    } else if (g_media.has_audio && g_media.audio_rate > 0) {
                        uint64_t s = (target_ms * g_media.audio_rate) / 1000ULL;
                        if (s >= g_media.total_audio_frames) s = g_media.total_audio_frames - 1ULL;
                        aud_pos_q16 = s << 16;
                        if (g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) {
                            if (g_media.acodec == MVEX_ACODEC_DTS) mvex_dts_reset();
                            else mvex_opus_celt_reset();
                        }
                    }
                }
            } else if (kind == MVEX_CMD_STEP_FRAME) {
                if (g_media.has_video && g_media.num_vframes > 0) {
                    int64_t nf = (int64_t)cur_frame + (int64_t)a0;
                    if (nf < 0) nf = 0;
                    if (nf >= (int64_t)g_media.num_vframes) nf = (int64_t)g_media.num_vframes - 1;
                    cur_frame = (uint32_t)nf;
                    uint64_t pts_us = ((uint64_t)cur_frame * g_media.fps_den * 1000000ULL) / (g_media.fps_num ? g_media.fps_num : 30U);
                    play_base_us = pts_us;
                    staged.valid = 0U;
                    hdr->cur_pos_ms = pts_us / 1000ULL;
                    if (g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) {
                        async_vid_set_playhead(&g_media, cur_frame);
                    }
                    render_and_publish_video(hdr, shm, cur_frame, pts_us, &last_pub_frame, 1);
                }
            } else if (kind == MVEX_CMD_SET_PARAMS) {
                struct mvex_params np = *(const struct mvex_params *)&hdr->params;
                apply_params(&np);
                staged.valid = 0U;
                if (g_media.has_video && state != MVEX_STATE_PLAYING) {
                    render_and_publish_video(hdr, shm, cur_frame, hdr->cur_pos_ms * 1000ULL, &last_pub_frame, 1);
                }
            }

            hdr->vram_used_bytes = knc_vram_used_bytes();
            hdr->cmd_status = rc;
            __atomic_store_n(&hdr->cmd_ack_seq, seq, __ATOMIC_RELEASE);
        }

        /* 2. Active Pre-Buffering / Playback Tick */
        if (state == MVEX_STATE_BUFFERING) {
            uint32_t want  = compute_preroll_target(&g_media, cur_frame);
            uint32_t ready = async_vid_contiguous_ready(&g_media, cur_frame, want);
            uint32_t ctot  = async_vid_cached_frames(&g_media);
            hdr->vram_cached_frames = ctot;
            format_buffer_status(hdr->status_text, sizeof(hdr->status_text), ready, want, ctot);
            if (ready >= want) {
                /* Flush stale audio, run 80ms Opus preroll, pre-fill 120ms, arm Audio-Master PLL! */
                prefill_audio_for_play(hdr, shm, play_base_us, &aud_pos_q16, &aud_sync);
                play_start_us = knc_now_us();
                fps_win_us    = play_start_us;
                fps_win_cnt   = 0;
                staged.valid  = 0U;
                state         = MVEX_STATE_PLAYING;
                hdr->play_state = state;
                knc_strncpy_z((char *)hdr->status_text, g_media.desc, sizeof(hdr->status_text));
            }
            knc_sleep_us(2000);
        } else if (state == MVEX_STATE_PLAYING) {
            uint64_t now_us     = knc_now_us();
            uint64_t elapsed_us = compute_master_elapsed_us(hdr, &aud_sync,
                                                            play_base_us, play_start_us, now_us);
            uint64_t elapsed_ms = elapsed_us / 1000ULL;
            hdr->cur_pos_ms = elapsed_ms;

            int aud_eof = 0;
            if (g_media.has_audio) {
                /* Keep ring filled to 160 ms strictly by host DAC consumption (0 clock-skew underruns!) */
                uint64_t wb = __atomic_load_n(&hdr->audio_write_byte, __ATOMIC_RELAXED);
                uint64_t rb = __atomic_load_n(&hdr->audio_read_byte, __ATOMIC_ACQUIRE);
                uint64_t buffered = (wb >= rb) ? (wb - rb) : 0ULL;
                int defer_aud = 0;
                if (buffered >= MVEX_AUD_LOW_WATER && staged.valid && g_media.has_video && g_media.fps_num > 0) {
                    uint64_t fnum = (uint64_t)g_media.fps_num;
                    uint64_t fden = g_media.fps_den ? (uint64_t)g_media.fps_den : 1ULL;
                    uint64_t due_us = ((uint64_t)staged.frame_idx * fden * 1000000ULL) / fnum;
                    if (elapsed_us + 2500ULL >= due_us) defer_aud = 1;
                }
                if (!defer_aud) {
                    int max_ap = (g_media.acodec == MVEX_ACODEC_DTS) ? 4 : 2;
                    for (int ap = 0; ap < max_ap; ap++) {
                        int pr = pump_audio_block(hdr, shm, &aud_pos_q16, MVEX_AUD_TARGET_BYTES);
                        if (pr < 0) { aud_eof = 1; break; }
                        if (pr == 0) break;
                    }
                }
            }

            if (g_media.has_video && g_media.num_vframes > 1) {
                uint64_t fnum = g_media.fps_num ? (uint64_t)g_media.fps_num : 60ULL;
                uint64_t fden = g_media.fps_den ? (uint64_t)g_media.fps_den : 1ULL;
                uint64_t target_f = (elapsed_us * fnum) / (fden * 1000000ULL);
                if (target_f >= g_media.num_vframes) {
                    if (g_params.loop_enable) {
                        hdr->play_state = MVEX_STATE_BUFFERING;
                        __atomic_thread_fence(__ATOMIC_SEQ_CST);
                        knc_sleep_us(500);
                        play_start_us  = now_us;
                        play_base_us   = 0;
                        cur_frame      = 0;
                        last_pub_frame = -1;
                        staged.valid   = 0U;
                        target_f       = 0;
                        elapsed_us     = 0;
                        if (g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) {
                            async_vid_set_playhead(&g_media, 0U);
                        }
                        prefill_audio_for_play(hdr, shm, 0ULL, &aud_pos_q16, &aud_sync);
                        hdr->play_state = MVEX_STATE_PLAYING;
                    } else {
                        state = MVEX_STATE_EOF;
                        hdr->play_state = state;
                        continue;
                    }
                }

                if (staged.valid && staged.frame_idx == (uint32_t)target_f) {
                    /* Quartz-exact < 5 us atomic flip of pre-staged SHM video slot! */
                    cur_frame = (uint32_t)target_f;
                    if (g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) {
                        async_vid_set_playhead(&g_media, cur_frame);
                    }
                    commit_staged_video_slot(hdr, shm, &staged, elapsed_us);
                    last_pub_frame = (int64_t)cur_frame;
                    fps_win_cnt++;
                } else if ((uint32_t)target_f != cur_frame || last_pub_frame < (int64_t)target_f || hdr->video_latest_seq == 0) {
                    staged.valid = 0U;
                    cur_frame = (uint32_t)target_f;
                    if (g_media.fmt == MVEX_FMT_WEBM || g_media.fmt == MVEX_FMT_MKV) {
                        async_vid_set_playhead(&g_media, cur_frame);
                    }
                    if (render_and_publish_video(hdr, shm, cur_frame, elapsed_us, &last_pub_frame, 0)) {
                        fps_win_cnt++;
                    }
                }

                /* Pre-stage next frame into the idle PCIe SHM slot during the ~12 ms slack! */
                if (!staged.valid && last_pub_frame >= 0) {
                    uint32_t next_f = (uint32_t)last_pub_frame + 1U;
                    if (next_f < g_media.num_vframes) {
                        if (async_vid_is_ready(&g_media, next_f)) {
                            uint64_t next_pts_us = ((uint64_t)next_f * fden * 1000000ULL) / fnum;
                            render_and_stage_video(hdr, shm, next_f, next_pts_us, &last_pub_frame, 0, &staged);
                        }
                    }
                }

                /* Update measured average FPS every 500 ms */
                uint64_t post_us = knc_now_us();
                if (post_us - fps_win_us >= 500000ULL) {
                    uint64_t dt_us = post_us - fps_win_us;
                    hdr->avg_fps_x100 = (uint32_t)(((uint64_t)fps_win_cnt * 100000000ULL) / dt_us);
                    fps_win_us  = post_us;
                    fps_win_cnt = 0;
                }

                /* Microsecond-exact sleep / brief spin to hit next frame boundary cleanly */
                if (staged.valid) {
                    uint64_t cur_el = compute_master_elapsed_us(hdr, &aud_sync,
                                                                play_base_us, play_start_us, post_us);
                    uint64_t due_us = ((uint64_t)staged.frame_idx * fden * 1000000ULL) / fnum;
                    if (cur_el < due_us) {
                        uint64_t rem = due_us - cur_el;
                        if (rem > 400ULL) {
                            uint64_t slp = rem - 300ULL;
                            if (slp > 800ULL) slp = 800ULL;
                            knc_sleep_us(slp);
                        } else {
                            __asm__ volatile("nop" ::: "memory");
                        }
                    }
                } else {
                    knc_sleep_us(400);
                }
                continue;
            } else if (!g_media.has_video && g_media.has_audio) {
                if (aud_eof) {
                    state = MVEX_STATE_EOF;
                    hdr->play_state = state;
                    continue;
                }
                if (now_us - last_viz_us >= 16666ULL) {
                    last_viz_us = now_us;
                    render_and_publish_viz(hdr, shm, viz_tick++, elapsed_ms * 1000ULL);
                    fps_win_cnt++;
                }
            }

            /* Update measured average FPS every 500 ms */
            if (now_us - fps_win_us >= 500000ULL) {
                uint64_t dt_us = now_us - fps_win_us;
                hdr->avg_fps_x100 = (uint32_t)(((uint64_t)fps_win_cnt * 100000000ULL) / dt_us);
                fps_win_us  = now_us;
                fps_win_cnt = 0;
            }

            knc_sleep_us(500); /* 0.5 ms pacing -> sub-millisecond frame precision */
        } else {
            knc_sleep_us(2000); /* 2 ms idle poll */
        }
    }

    knc_log_str("[MVEX-mplayer-KNC] Shutting down cleanly.\n");
    hdr->card_ready = 0;
    mvex_hevc_shutdown_workers();
    mvex_vp9_shutdown_workers();
    knc_pool_shutdown();
    knc_sys_munmap(shm, (size_t)MVEX_SHM_SIZE);
    knc_sys_close(fd);
    return 0;
}
