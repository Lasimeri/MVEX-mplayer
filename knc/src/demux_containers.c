/*
 * demux_containers.c -- From-Scratch Container Demuxers & Simple Media Decoders
 * running 100% natively on the Intel Xeon Phi 7120A (zero host CPU, zero x87):
 *   - RIFF/AVI (MJPEG video + PCM audio)
 *   - Y4M (YUV4MPEG2 420 / 422 / 444 video)
 *   - RIFF/WAVE (8/16/24/32-bit integer PCM + IEEE float32 PCM)
 *   - FLAC dispatch (delegates to dec_flac.c)
 *   - Standalone JPEG, BMP (24/32-bit), PPM (P6)
 */
#include "decoders.h"
#include "knc_rt.h"

static uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int fourcc_eq(const uint8_t *p, const char s[4]) {
    return p[0] == (uint8_t)s[0] && p[1] == (uint8_t)s[1] &&
           p[2] == (uint8_t)s[2] && p[3] == (uint8_t)s[3];
}

static uint32_t parse_u32_ascii(const uint8_t **pp, const uint8_t *end) {
    const uint8_t *p = *pp;
    uint32_t v = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        v = v * 10U + (uint32_t)(*p - '0');
        p++;
    }
    *pp = p;
    return v;
}

/* Convert raw interleaved PCM bytes into 64B-aligned planar float32 L/R in GDDR5
 * using our 512-bit MVEX-ASM PCM up-convert kernels! */
static int decode_pcm_to_planar_f32(const uint8_t *raw, uint64_t raw_bytes,
                                    uint32_t ch, uint32_t bits, uint32_t is_float,
                                    float *out_l, float *out_r,
                                    uint64_t *out_frames, uint64_t *mvex_ops) {
    if (ch == 0 || bits == 0) return -1;
    uint32_t bps = bits / 8U;
    uint32_t frame_bytes = ch * bps;
    if (frame_bytes == 0) return -1;
    uint64_t nframes = raw_bytes / frame_bytes;
    uint64_t pad_n   = (nframes + 15ULL) & ~15ULL;

    if (bits == 16 && !is_float) {
        int16_t *tmp_l = (int16_t *)knc_vram_alloc_media((size_t)(pad_n * sizeof(int16_t)));
        int16_t *tmp_r = (int16_t *)knc_vram_alloc_media((size_t)(pad_n * sizeof(int16_t)));
        if (!tmp_l || !tmp_r) return -1;
        const int16_t *s = (const int16_t *)raw;
        for (uint64_t i = 0; i < nframes; i++) {
            tmp_l[i] = s[i * ch];
            tmp_r[i] = (ch >= 2) ? s[i * ch + 1] : tmp_l[i];
        }
        for (uint64_t i = nframes; i < pad_n; i++) { tmp_l[i] = 0; tmp_r[i] = 0; }
        mvex_pcm_s16_to_f32(tmp_l, out_l, (uint32_t)pad_n);
        mvex_pcm_s16_to_f32(tmp_r, out_r, (uint32_t)pad_n);
        if (mvex_ops) *mvex_ops += (pad_n >> 4) * 6ULL;
    } else if (bits == 8 && !is_float) {
        uint8_t *tmp_l = (uint8_t *)knc_vram_alloc_media((size_t)pad_n);
        uint8_t *tmp_r = (uint8_t *)knc_vram_alloc_media((size_t)pad_n);
        if (!tmp_l || !tmp_r) return -1;
        for (uint64_t i = 0; i < nframes; i++) {
            tmp_l[i] = raw[i * ch];
            tmp_r[i] = (ch >= 2) ? raw[i * ch + 1] : tmp_l[i];
        }
        for (uint64_t i = nframes; i < pad_n; i++) { tmp_l[i] = 128; tmp_r[i] = 128; }
        mvex_pcm_u8_to_f32(tmp_l, out_l, (uint32_t)pad_n);
        mvex_pcm_u8_to_f32(tmp_r, out_r, (uint32_t)pad_n);
        if (mvex_ops) *mvex_ops += (pad_n >> 4) * 8ULL;
    } else if (bits == 24 && !is_float) {
        int32_t *tmp_l = (int32_t *)knc_vram_alloc_media((size_t)(pad_n * sizeof(int32_t)));
        int32_t *tmp_r = (int32_t *)knc_vram_alloc_media((size_t)(pad_n * sizeof(int32_t)));
        if (!tmp_l || !tmp_r) return -1;
        for (uint64_t i = 0; i < nframes; i++) {
            const uint8_t *p0 = raw + i * frame_bytes;
            int32_t v0 = ((int32_t)p0[0] << 8) | ((int32_t)p0[1] << 16) | ((int32_t)p0[2] << 24);
            tmp_l[i] = v0;
            if (ch >= 2) {
                const uint8_t *p1 = p0 + 3;
                tmp_r[i] = ((int32_t)p1[0] << 8) | ((int32_t)p1[1] << 16) | ((int32_t)p1[2] << 24);
            } else {
                tmp_r[i] = v0;
            }
        }
        for (uint64_t i = nframes; i < pad_n; i++) { tmp_l[i] = 0; tmp_r[i] = 0; }
        mvex_pcm_s32_to_f32(tmp_l, out_l, (uint32_t)pad_n);
        mvex_pcm_s32_to_f32(tmp_r, out_r, (uint32_t)pad_n);
        if (mvex_ops) *mvex_ops += (pad_n >> 4) * 6ULL;
    } else if (bits == 32 && !is_float) {
        int32_t *tmp_l = (int32_t *)knc_vram_alloc_media((size_t)(pad_n * sizeof(int32_t)));
        int32_t *tmp_r = (int32_t *)knc_vram_alloc_media((size_t)(pad_n * sizeof(int32_t)));
        if (!tmp_l || !tmp_r) return -1;
        const int32_t *s = (const int32_t *)raw;
        for (uint64_t i = 0; i < nframes; i++) {
            tmp_l[i] = s[i * ch];
            tmp_r[i] = (ch >= 2) ? s[i * ch + 1] : tmp_l[i];
        }
        for (uint64_t i = nframes; i < pad_n; i++) { tmp_l[i] = 0; tmp_r[i] = 0; }
        mvex_pcm_s32_to_f32(tmp_l, out_l, (uint32_t)pad_n);
        mvex_pcm_s32_to_f32(tmp_r, out_r, (uint32_t)pad_n);
        if (mvex_ops) *mvex_ops += (pad_n >> 4) * 6ULL;
    } else if (bits == 32 && is_float) {
        const uint32_t *s = (const uint32_t *)raw;
        uint32_t *dl = (uint32_t *)out_l;
        uint32_t *dr = (uint32_t *)out_r;
        for (uint64_t i = 0; i < nframes; i++) {
            dl[i] = s[i * ch];
            dr[i] = (ch >= 2) ? s[i * ch + 1] : dl[i];
        }
        for (uint64_t i = nframes; i < pad_n; i++) { dl[i] = 0; dr[i] = 0; }
    } else {
        return -1;
    }

    *out_frames = nframes;
    return 0;
}

/* ==== RIFF/WAVE Parser ==== */
static int parse_wav(struct mvex_media_ctx *ctx) {
    const uint8_t *d = ctx->file_data;
    uint64_t sz = ctx->file_size;
    if (sz < 44) return -1;

    uint16_t audio_fmt = 0, ch = 0, bits = 0;
    uint32_t rate = 0;
    const uint8_t *pcm_ptr = (const uint8_t *)0;
    uint64_t pcm_bytes = 0;

    uint64_t pos = 12;
    while (pos + 8 <= sz) {
        uint32_t csz = rd_le32(d + pos + 4);
        if (pos + 8 + csz > sz) csz = (uint32_t)(sz - pos - 8);
        if (fourcc_eq(d + pos, "fmt ") && csz >= 16) {
            audio_fmt = rd_le16(d + pos + 8);
            ch        = rd_le16(d + pos + 10);
            rate      = rd_le32(d + pos + 12);
            bits      = rd_le16(d + pos + 22);
            if (audio_fmt == 0xFFFE && csz >= 40) {
                audio_fmt = rd_le16(d + pos + 32); /* WAVE_FORMAT_EXTENSIBLE subformat */
            }
        } else if (fourcc_eq(d + pos, "data")) {
            pcm_ptr   = d + pos + 8;
            pcm_bytes = csz;
        }
        pos += 8 + csz + (csz & 1U);
    }

    if (!pcm_ptr || pcm_bytes == 0 || ch == 0 || rate == 0) return -1;
    if (audio_fmt != 1 && audio_fmt != 3) return -1;

    uint32_t frame_bytes = (uint32_t)ch * (bits / 8U);
    uint64_t nframes = pcm_bytes / frame_bytes;
    uint64_t pad_n   = (nframes + 15ULL) & ~15ULL;

    ctx->pcm_l = (float *)knc_vram_alloc_media((size_t)(pad_n * sizeof(float)));
    ctx->pcm_r = (float *)knc_vram_alloc_media((size_t)(pad_n * sizeof(float)));
    if (!ctx->pcm_l || !ctx->pcm_r) return -1;

    if (decode_pcm_to_planar_f32(pcm_ptr, pcm_bytes, ch, bits, (audio_fmt == 3),
                                 ctx->pcm_l, ctx->pcm_r,
                                 &ctx->total_audio_frames, &ctx->mvex_ops_accum) != 0) {
        return -1;
    }

    ctx->fmt        = MVEX_FMT_WAV;
    ctx->has_video  = 0;
    ctx->has_audio  = 1;
    ctx->audio_rate = rate;
    ctx->audio_ch   = ch;
    ctx->audio_bits = bits;
    ctx->audio_is_float = (audio_fmt == 3);
    knc_strncpy_z(ctx->desc, "WAV PCM (KNC 512-bit MVEX DSP + Visualizer)", sizeof(ctx->desc));
    return 0;
}

/* ==== RIFF/AVI (MJPEG + PCM) Parser ==== */
static int parse_avi(struct mvex_media_ctx *ctx) {
    const uint8_t *d = ctx->file_data;
    uint64_t sz = ctx->file_size;
    if (sz < 64) return -1;

    uint32_t us_per_frame = 33333;
    uint32_t str_idx = 0;
    int vid_stream = -1, aud_stream = -1;
    uint32_t a_fmt = 0, a_ch = 0, a_rate = 0, a_bits = 0;
    uint64_t movi_off = 0, movi_end = 0;

    /* Pass 1: Walk top-level RIFF chunks + hdrl LIST */
    uint64_t pos = 12;
    while (pos + 8 <= sz) {
        uint32_t csz = rd_le32(d + pos + 4);
        if (pos + 8 + csz > sz) csz = (uint32_t)(sz - pos - 8);
        if (fourcc_eq(d + pos, "LIST") && csz >= 4) {
            if (fourcc_eq(d + pos + 8, "hdrl")) {
                uint64_t hp = pos + 12;
                uint64_t hend = pos + 8 + csz;
                while (hp + 8 <= hend) {
                    uint32_t hsz = rd_le32(d + hp + 4);
                    if (hp + 8 + hsz > hend) break;
                    if (fourcc_eq(d + hp, "avih") && hsz >= 40) {
                        us_per_frame = rd_le32(d + hp + 8);
                        ctx->src_w   = rd_le32(d + hp + 40);
                        ctx->src_h   = rd_le32(d + hp + 44);
                    } else if (fourcc_eq(d + hp, "LIST") && hsz >= 4 && fourcc_eq(d + hp + 8, "strl")) {
                        uint64_t sp = hp + 12;
                        uint64_t send = hp + 8 + hsz;
                        int is_v = 0, is_a = 0;
                        while (sp + 8 <= send) {
                            uint32_t ssz = rd_le32(d + sp + 4);
                            if (sp + 8 + ssz > send) break;
                            if (fourcc_eq(d + sp, "strh") && ssz >= 28) {
                                if (fourcc_eq(d + sp + 8, "vids")) {
                                    is_v = 1;
                                    vid_stream = (int)str_idx;
                                    uint32_t scale = rd_le32(d + sp + 28);
                                    uint32_t rate  = rd_le32(d + sp + 32);
                                    if (scale > 0 && rate > 0) {
                                        ctx->fps_num = rate;
                                        ctx->fps_den = scale;
                                    }
                                } else if (fourcc_eq(d + sp + 8, "auds")) {
                                    is_a = 1;
                                    aud_stream = (int)str_idx;
                                }
                            } else if (fourcc_eq(d + sp, "strf")) {
                                if (is_v && ssz >= 20) {
                                    uint32_t bw = rd_le32(d + sp + 12);
                                    uint32_t bh = rd_le32(d + sp + 16);
                                    if (bw > 0 && bh > 0) { ctx->src_w = bw; ctx->src_h = bh; }
                                } else if (is_a && ssz >= 16) {
                                    a_fmt  = rd_le16(d + sp + 8);
                                    a_ch   = rd_le16(d + sp + 10);
                                    a_rate = rd_le32(d + sp + 12);
                                    a_bits = rd_le16(d + sp + 22);
                                }
                            }
                            sp += 8 + ssz + (ssz & 1U);
                        }
                        str_idx++;
                    }
                    hp += 8 + hsz + (hsz & 1U);
                }
            } else if (fourcc_eq(d + pos + 8, "movi")) {
                movi_off = pos + 12;
                movi_end = pos + 8 + csz;
            }
        }
        pos += 8 + csz + (csz & 1U);
    }

    if (movi_off == 0) return -1;

    /* Pass 2: Scan movi for video (dc/db) and audio (wb) chunks (handles rec LISTs too) */
    ctx->cap_vframes = 262144U;
    ctx->vframes = (struct mvex_chunk_ref *)knc_vram_alloc_media(
        (size_t)ctx->cap_vframes * sizeof(struct mvex_chunk_ref));
    if (!ctx->vframes) return -1;

    uint64_t total_aud_bytes = 0;
    uint64_t mp = movi_off;
    while (mp + 8 <= movi_end) {
        uint32_t csz = rd_le32(d + mp + 4);
        if (mp + 8 + csz > movi_end) break;
        if (fourcc_eq(d + mp, "LIST") && csz >= 4 && fourcc_eq(d + mp + 8, "rec ")) {
            mp += 12;
            continue;
        }
        uint8_t c0 = d[mp], c1 = d[mp + 1], c2 = d[mp + 2], c3 = d[mp + 3];
        int snum = -1;
        if (c0 >= '0' && c0 <= '9' && c1 >= '0' && c1 <= '9') {
            snum = (c0 - '0') * 10 + (c1 - '0');
        }
        if (snum == vid_stream && ((c2 == 'd' && c3 == 'c') || (c2 == 'd' && c3 == 'b'))) {
            if (csz >= 16 && ctx->num_vframes < ctx->cap_vframes) {
                ctx->vframes[ctx->num_vframes].offset = mp + 8;
                ctx->vframes[ctx->num_vframes].size   = csz;
                ctx->vframes[ctx->num_vframes].flags  = 0;
                ctx->num_vframes++;
            }
        } else if (snum == aud_stream && c2 == 'w' && c3 == 'b') {
            total_aud_bytes += csz;
        }
        mp += 8 + csz + (csz & 1U);
    }

    if (ctx->num_vframes == 0) return -1;

    /* Probe first JPEG frame if avih/strf lacked dims */
    if (ctx->src_w == 0 || ctx->src_h == 0) {
        mvex_jpeg_probe(d + ctx->vframes[0].offset, ctx->vframes[0].size,
                        &ctx->src_w, &ctx->src_h);
    }
    if (ctx->src_w == 0 || ctx->src_h == 0) return -1;

    if (ctx->fps_num == 0 || ctx->fps_den == 0) {
        ctx->fps_num = 1000000U;
        ctx->fps_den = (us_per_frame > 0) ? us_per_frame : 33333U;
    }

    /* Assemble interleaved audio chunks into contiguous GDDR5 buffer & MVEX-convert to float32 */
    if (aud_stream >= 0 && total_aud_bytes > 0 && (a_fmt == 1 || a_fmt == 3) && a_ch > 0 && a_rate > 0) {
        uint8_t *raw_aud = (uint8_t *)knc_vram_alloc_media((size_t)total_aud_bytes);
        if (raw_aud) {
            uint64_t wp = 0;
            mp = movi_off;
            while (mp + 8 <= movi_end) {
                uint32_t csz = rd_le32(d + mp + 4);
                if (mp + 8 + csz > movi_end) break;
                if (fourcc_eq(d + mp, "LIST") && csz >= 4 && fourcc_eq(d + mp + 8, "rec ")) {
                    mp += 12; continue;
                }
                int snum = -1;
                if (d[mp] >= '0' && d[mp] <= '9' && d[mp + 1] >= '0' && d[mp + 1] <= '9') {
                    snum = (d[mp] - '0') * 10 + (d[mp + 1] - '0');
                }
                if (snum == aud_stream && d[mp + 2] == 'w' && d[mp + 3] == 'b') {
                    knc_memcpy_small(raw_aud + wp, d + mp + 8, csz);
                    wp += csz;
                }
                mp += 8 + csz + (csz & 1U);
            }
            uint32_t fb = a_ch * (a_bits / 8U);
            uint64_t nf = (fb > 0) ? (wp / fb) : 0;
            uint64_t pad_n = (nf + 15ULL) & ~15ULL;
            ctx->pcm_l = (float *)knc_vram_alloc_media((size_t)(pad_n * sizeof(float)));
            ctx->pcm_r = (float *)knc_vram_alloc_media((size_t)(pad_n * sizeof(float)));
            if (ctx->pcm_l && ctx->pcm_r &&
                decode_pcm_to_planar_f32(raw_aud, wp, a_ch, a_bits, (a_fmt == 3),
                                         ctx->pcm_l, ctx->pcm_r,
                                         &ctx->total_audio_frames, &ctx->mvex_ops_accum) == 0) {
                ctx->has_audio  = 1;
                ctx->audio_rate = a_rate;
                ctx->audio_ch   = a_ch;
                ctx->audio_bits = a_bits;
            }
        }
    }

    ctx->fmt           = MVEX_FMT_AVI_MJPEG;
    ctx->has_video     = 1;
    ctx->limited_range = 0; /* JPEG full range BT.601 */
    knc_strncpy_z(ctx->desc, "AVI MJPEG + PCM (KNC 512-bit MVEX 16-Block IDCT + DSP)", sizeof(ctx->desc));
    return 0;
}

/* ==== Y4M (YUV4MPEG2) Parser ==== */
static int parse_y4m(struct mvex_media_ctx *ctx) {
    const uint8_t *d = ctx->file_data;
    const uint8_t *end = d + ctx->file_size;
    const uint8_t *nl = d;
    while (nl < end && *nl != '\n') nl++;
    if (nl >= end) return -1;

    ctx->fps_num    = 30;
    ctx->fps_den    = 1;
    ctx->y4m_chroma = 420;

    const uint8_t *p = d + 10; /* after "YUV4MPEG2 " */
    while (p < nl) {
        while (p < nl && *p == ' ') p++;
        if (p >= nl) break;
        uint8_t tag = *p++;
        if (tag == 'W') ctx->src_w = parse_u32_ascii(&p, nl);
        else if (tag == 'H') ctx->src_h = parse_u32_ascii(&p, nl);
        else if (tag == 'F') {
            ctx->fps_num = parse_u32_ascii(&p, nl);
            if (p < nl && *p == ':') { p++; ctx->fps_den = parse_u32_ascii(&p, nl); }
        } else if (tag == 'C') {
            uint32_t cs = parse_u32_ascii(&p, nl);
            if (cs == 420 || cs == 422 || cs == 444) ctx->y4m_chroma = cs;
        }
        while (p < nl && *p != ' ') p++;
    }
    if (ctx->src_w == 0 || ctx->src_h == 0) return -1;
    if (ctx->fps_num == 0) ctx->fps_num = 30;
    if (ctx->fps_den == 0) ctx->fps_den = 1;

    uint64_t y_sz = (uint64_t)ctx->src_w * ctx->src_h;
    uint64_t uv_sz = (ctx->y4m_chroma == 444) ? y_sz :
                     (ctx->y4m_chroma == 422) ? ((uint64_t)((ctx->src_w + 1) / 2) * ctx->src_h) :
                                                ((uint64_t)((ctx->src_w + 1) / 2) * ((ctx->src_h + 1) / 2));
    uint64_t fbytes = y_sz + 2ULL * uv_sz;

    ctx->cap_vframes = 131072U;
    ctx->vframes = (struct mvex_chunk_ref *)knc_vram_alloc_media(
        (size_t)ctx->cap_vframes * sizeof(struct mvex_chunk_ref));
    if (!ctx->vframes) return -1;

    const uint8_t *fp = nl + 1;
    while (fp + 6 <= end && ctx->num_vframes < ctx->cap_vframes) {
        if (knc_memcmp(fp, "FRAME", 5) != 0) break;
        while (fp < end && *fp != '\n') fp++;
        if (fp >= end) break;
        fp++;
        if ((uint64_t)(end - fp) < fbytes) break;
        ctx->vframes[ctx->num_vframes].offset = (uint64_t)(fp - d);
        ctx->vframes[ctx->num_vframes].size   = (uint32_t)fbytes;
        ctx->num_vframes++;
        fp += fbytes;
    }
    if (ctx->num_vframes == 0) return -1;

    ctx->fmt           = MVEX_FMT_Y4M;
    ctx->has_video     = 1;
    ctx->has_audio     = 0;
    ctx->limited_range = 1; /* BT.709 limited */
    knc_strncpy_z(ctx->desc, "YUV4MPEG2 Raw Video (KNC 512-bit MVEX BT.709 + FX)", sizeof(ctx->desc));
    return 0;
}

/* ==== Standalone JPEG / BMP / PPM Parsers ==== */
static int parse_single_image(struct mvex_media_ctx *ctx, uint32_t fmt) {
    const uint8_t *d = ctx->file_data;
    uint64_t sz = ctx->file_size;
    if (fmt == MVEX_FMT_JPEG) {
        if (mvex_jpeg_probe(d, (size_t)sz, &ctx->src_w, &ctx->src_h) != 0) return -1;
        knc_strncpy_z(ctx->desc, "JPEG Image (KNC 512-bit MVEX 16-Block IDCT)", sizeof(ctx->desc));
    } else if (fmt == MVEX_FMT_BMP) {
        if (sz < 54) return -1;
        int32_t bw = (int32_t)rd_le32(d + 18);
        int32_t bh = (int32_t)rd_le32(d + 22);
        ctx->src_w = (uint32_t)(bw < 0 ? -bw : bw);
        ctx->src_h = (uint32_t)(bh < 0 ? -bh : bh);
        if (ctx->src_w == 0 || ctx->src_h == 0) return -1;
        knc_strncpy_z(ctx->desc, "BMP Image (KNC 512-bit MVEX Pipeline)", sizeof(ctx->desc));
    } else if (fmt == MVEX_FMT_PPM) {
        const uint8_t *p = d + 2, *end = d + sz;
        for (int pass = 0; pass < 3; pass++) {
            while (p < end) {
                while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
                if (p < end && *p == '#') { while (p < end && *p != '\n') p++; }
                else break;
            }
            uint32_t v = parse_u32_ascii(&p, end);
            if (pass == 0) ctx->src_w = v;
            else if (pass == 1) ctx->src_h = v;
        }
        if (ctx->src_w == 0 || ctx->src_h == 0) return -1;
        knc_strncpy_z(ctx->desc, "PPM P6 Image (KNC 512-bit MVEX Pipeline)", sizeof(ctx->desc));
    }
    ctx->vframes = (struct mvex_chunk_ref *)knc_vram_alloc_media(sizeof(struct mvex_chunk_ref));
    if (!ctx->vframes) return -1;
    ctx->vframes[0].offset = 0;
    ctx->vframes[0].size   = (uint32_t)sz;
    ctx->num_vframes = 1;
    ctx->fmt         = fmt;
    ctx->has_video   = 1;
    ctx->has_audio   = 0;
    ctx->fps_num     = 30;
    ctx->fps_den     = 1;
    return 0;
}

/* Allocate video working planes + multi-frame GDDR5 lookahead cache */
static int alloc_video_vram_buffers(struct mvex_media_ctx *ctx) {
    if (!ctx->has_video) return 0;
    ctx->pad_w = (ctx->src_w + 15U) & ~15U;
    ctx->pad_h = (ctx->src_h + 15U) & ~15U;
    size_t psize = (size_t)ctx->pad_w * ctx->pad_h;

    if (ctx->fmt != MVEX_FMT_MKV) {
        ctx->y_plane = (uint8_t *)knc_vram_alloc_media(psize + 64U);
        ctx->u_plane = (uint8_t *)knc_vram_alloc_media(psize + 64U);
        ctx->v_plane = (uint8_t *)knc_vram_alloc_media(psize + 64U);
        if (!ctx->y_plane || !ctx->u_plane || !ctx->v_plane) return -1;
    }
    ctx->rgba_native = (uint32_t *)knc_vram_alloc_media(psize * 4U + 64U);
    ctx->rgba_fx     = (uint32_t *)knc_vram_alloc_media(psize * 4U + 64U);
    ctx->rgba_scaled = (uint32_t *)knc_vram_alloc_media(3840ULL * 2160ULL * 4ULL);
    if (!ctx->rgba_native || !ctx->rgba_fx || !ctx->rgba_scaled) {
        return -1;
    }

    /* Allocate up to 2 GiB GDDR5 RGBA frame cache for non-WebM/MKV (VP9 & HEVC own dedicated pools!) */
    if (ctx->fmt != MVEX_FMT_WEBM && ctx->fmt != MVEX_FMT_MKV) {
        uint64_t frame_bytes = (uint64_t)psize * 4ULL;
        uint32_t cap = (uint32_t)((2ULL << 30) / (frame_bytes > 0 ? frame_bytes : 1ULL));
        if (cap > ctx->num_vframes) cap = ctx->num_vframes;
        if (cap > 256U) cap = 256U;
        if (cap >= 2U) {
            ctx->cache_frames = (uint32_t *)knc_vram_alloc_media((size_t)cap * (size_t)frame_bytes);
            ctx->cache_tag    = (int64_t *)knc_vram_alloc_media((size_t)cap * sizeof(int64_t));
            if (ctx->cache_frames && ctx->cache_tag) {
                ctx->cache_cap = cap;
                for (uint32_t i = 0; i < cap; i++) ctx->cache_tag[i] = -1;
            }
        }
    }
    return 0;
}

int mvex_media_open(struct mvex_media_ctx *ctx, uint8_t *file_data, uint64_t file_size) {
    knc_memzero(ctx, sizeof(*ctx));
    ctx->file_data = file_data;
    ctx->file_size = file_size;
    if (!file_data || file_size < 12) return -1;

    int rc = -1;
    if (file_data[0] == 0x1A && file_data[1] == 0x45 &&
        file_data[2] == 0xDF && file_data[3] == 0xA3) {
        rc = mvex_webm_parse(ctx);
        if (rc == 0) {
            if (ctx->has_video) {
                if (ctx->vcodec == MVEX_VCODEC_HEVC) {
                    if (mvex_hevc_init(ctx) != 0) rc = -3;
                } else {
                    if (mvex_vp9_init(ctx) != 0) rc = -3;
                }
            }
            if (rc == 0 && ctx->has_audio) {
                if (ctx->acodec == MVEX_ACODEC_DTS) {
                    mvex_dts_reset();
                } else {
                    mvex_opus_celt_reset();
                }
            }
        }
    } else if (fourcc_eq(file_data, "RIFF") && fourcc_eq(file_data + 8, "AVI ")) {
        rc = parse_avi(ctx);
    } else if (fourcc_eq(file_data, "RIFF") && fourcc_eq(file_data + 8, "WAVE")) {
        rc = parse_wav(ctx);
    } else if (fourcc_eq(file_data, "fLaC")) {
        rc = mvex_flac_decode_all(ctx);
    } else if (file_size >= 10 && knc_memcmp(file_data, "YUV4MPEG2 ", 10) == 0) {
        rc = parse_y4m(ctx);
    } else if (file_data[0] == 0xFF && file_data[1] == 0xD8) {
        rc = parse_single_image(ctx, MVEX_FMT_JPEG);
    } else if (file_data[0] == 'B' && file_data[1] == 'M') {
        rc = parse_single_image(ctx, MVEX_FMT_BMP);
    } else if (file_data[0] == 'P' && file_data[1] == '6') {
        rc = parse_single_image(ctx, MVEX_FMT_PPM);
    } else {
        return -2;
    }

    if (rc != 0) return rc;
    return alloc_video_vram_buffers(ctx);
}

/* Parallel 512-bit MVEX YUV -> RGBA conversion worker */
struct yuv_row_job {
    const uint8_t *y;
    const uint8_t *u;
    const uint8_t *v;
    uint32_t      *dst;
    uint32_t       pad_w;
    const struct mvex_video_fx_vec *fx;
};

static void yuv_to_rgba_worker(uint32_t tid, uint32_t y0, uint32_t y1, void *arg) {
    (void)tid;
    struct yuv_row_job *j = (struct yuv_row_job *)arg;
    for (uint32_t row = y0; row < y1; row++) {
        size_t off = (size_t)row * j->pad_w;
        mvex_yuv_row_to_rgba(j->y + off, j->u + off, j->v + off,
                             j->dst + off, j->pad_w, j->fx);
    }
}

int mvex_decode_video_frame(struct mvex_media_ctx *ctx, uint32_t frame_idx,
                            const struct mvex_video_fx_vec *fx,
                            uint64_t *out_mvex_ops, uint64_t *out_idct_blocks) {
    if (!ctx->has_video || frame_idx >= ctx->num_vframes) return -1;
    if (ctx->fmt == MVEX_FMT_WEBM) {
        return mvex_vp9_get_rgba(ctx, frame_idx, fx, out_mvex_ops, (uint32_t *)0);
    }
    if (ctx->fmt == MVEX_FMT_MKV) {
        return mvex_hevc_get_rgba(ctx, frame_idx, fx, out_mvex_ops, (uint32_t *)0);
    }
    const struct mvex_chunk_ref *ref = &ctx->vframes[frame_idx];
    const uint8_t *src = ctx->file_data + ref->offset;

    if (ctx->fmt == MVEX_FMT_AVI_MJPEG || ctx->fmt == MVEX_FMT_JPEG) {
        if (mvex_jpeg_decode_yuv(src, ref->size,
                                 ctx->y_plane, ctx->u_plane, ctx->v_plane,
                                 ctx->pad_w, ctx->pad_h,
                                 (uint32_t *)0, (uint32_t *)0,
                                 out_idct_blocks, out_mvex_ops) != 0) {
            return -1;
        }
    } else if (ctx->fmt == MVEX_FMT_Y4M) {
        uint32_t w = ctx->src_w, h = ctx->src_h;
        uint32_t cw = (ctx->y4m_chroma == 444) ? w : ((w + 1U) / 2U);
        uint32_t ch = (ctx->y4m_chroma == 420) ? ((h + 1U) / 2U) : h;
        const uint8_t *sy = src;
        const uint8_t *su = sy + (size_t)w * h;
        const uint8_t *sv = su + (size_t)cw * ch;
        for (uint32_t row = 0; row < h; row++) {
            uint8_t *dy = ctx->y_plane + (size_t)row * ctx->pad_w;
            uint8_t *du = ctx->u_plane + (size_t)row * ctx->pad_w;
            uint8_t *dv = ctx->v_plane + (size_t)row * ctx->pad_w;
            knc_memcpy_small(dy, sy + (size_t)row * w, w);
            uint32_t crow = (ctx->y4m_chroma == 420) ? (row >> 1) : row;
            const uint8_t *ru = su + (size_t)crow * cw;
            const uint8_t *rv = sv + (size_t)crow * cw;
            if (ctx->y4m_chroma == 444) {
                knc_memcpy_small(du, ru, w);
                knc_memcpy_small(dv, rv, w);
            } else {
                for (uint32_t x = 0; x < w; x++) {
                    du[x] = ru[x >> 1];
                    dv[x] = rv[x >> 1];
                }
            }
        }
    } else if (ctx->fmt == MVEX_FMT_BMP) {
        uint32_t pix_off = rd_le32(src + 10);
        int32_t  bh      = (int32_t)rd_le32(src + 22);
        uint16_t bpp     = rd_le16(src + 28);
        int bottom_up    = (bh > 0);
        uint32_t stride  = ((ctx->src_w * (bpp / 8U)) + 3U) & ~3U;
        for (uint32_t y = 0; y < ctx->src_h; y++) {
            uint32_t sy = bottom_up ? (ctx->src_h - 1U - y) : y;
            const uint8_t *sp = src + pix_off + (size_t)sy * stride;
            uint32_t *dp = ctx->rgba_native + (size_t)y * ctx->pad_w;
            for (uint32_t x = 0; x < ctx->src_w; x++) {
                uint8_t b = sp[0], g = sp[1], r = sp[2];
                dp[x] = 0xFF000000U | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r;
                sp += (bpp / 8U);
            }
        }
        return 0;
    } else if (ctx->fmt == MVEX_FMT_PPM) {
        const uint8_t *p = src + 2, *end = src + ref->size;
        for (int pass = 0; pass < 3; pass++) {
            while (p < end) {
                while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
                if (p < end && *p == '#') { while (p < end && *p != '\n') p++; }
                else break;
            }
            (void)parse_u32_ascii(&p, end);
        }
        if (p < end) p++; /* single whitespace byte before raw RGB */
        for (uint32_t y = 0; y < ctx->src_h; y++) {
            uint32_t *dp = ctx->rgba_native + (size_t)y * ctx->pad_w;
            for (uint32_t x = 0; x < ctx->src_w && p + 3 <= end; x++) {
                dp[x] = 0xFF000000U | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0];
                p += 3;
            }
        }
        return 0;
    } else {
        return -1;
    }

    /* Convert YUV -> RGBA8888 + Brightness/Contrast/Saturation/Gamma via 512-bit MVEX-ASM! */
    struct yuv_row_job job;
    job.y     = ctx->y_plane;
    job.u     = ctx->u_plane;
    job.v     = ctx->v_plane;
    job.dst   = ctx->rgba_native;
    job.pad_w = ctx->pad_w;
    job.fx    = fx;
    knc_pool_parallel_for(ctx->src_h, 8U, yuv_to_rgba_worker, &job);

    if (out_mvex_ops) {
        uint64_t vecs = (uint64_t)(ctx->pad_w >> 4) * ctx->src_h;
        *out_mvex_ops += vecs * (fx->do_gamma ? 52ULL : 34ULL);
    }
    return 0;
}
