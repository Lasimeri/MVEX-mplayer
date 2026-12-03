/*
 * dec_flac.c -- Complete From-Scratch Native FLAC Lossless Audio Decoder for KNC 7120A.
 *
 * Implements RFC 9639 / Xiph FLAC bitstream decoding natively on the Xeon Phi:
 *   - fLaC magic + STREAMINFO metadata block parsing
 *   - Frame sync (0xFFF8 / 0xFFF9), block size, sample rate, channel assignment, bit depth
 *   - UTF-8 coded frame/sample index
 *   - Subframe types: CONSTANT, VERBATIM, FIXED (orders 0..4), LPC (orders 1..32)
 *   - Wasted bits per sample
 *   - 4-bit (RICE) and 5-bit (RICE2) residual partitions with escape codes
 *   - Stereo decorrelation (Left-Side, Right-Side, Mid-Side) via 512-bit MVEX-ASM
 *     `mvex_flac_decorrelate`!
 *   - Normalization to planar float32 via 512-bit MVEX-ASM `mvex_pcm_s32_to_f32`!
 *
 * ZERO x87 instructions, ZERO libc, ZERO libFLAC!
 */
#include "decoders.h"
#include "knc_rt.h"

struct flac_br {
    const uint8_t *data;
    uint64_t size;
    uint64_t pos;       /* byte index */
    uint64_t buf;
    int      bits;
};

static inline void fbr_init(struct flac_br *br, const uint8_t *d, uint64_t sz, uint64_t off) {
    br->data = d;
    br->size = sz;
    br->pos  = off;
    br->buf  = 0;
    br->bits = 0;
}

static inline void fbr_refill(struct flac_br *br) {
    while (br->bits <= 56 && br->pos < br->size) {
        br->buf = (br->buf << 8) | br->data[br->pos++];
        br->bits += 8;
    }
}

static inline uint32_t fbr_read_u(struct flac_br *br, int n) {
    if (n == 0) return 0;
    if (br->bits < n) fbr_refill(br);
    if (br->bits < n) {
        int avail = br->bits;
        uint32_t v = (avail > 0) ? (uint32_t)(br->buf << (n - avail)) : 0;
        br->bits = 0;
        return v & ((n == 32) ? 0xFFFFFFFFU : ((1U << n) - 1U));
    }
    br->bits -= n;
    uint64_t mask = (n == 32) ? 0xFFFFFFFFULL : ((1ULL << n) - 1ULL);
    return (uint32_t)((br->buf >> br->bits) & mask);
}

static inline int32_t fbr_read_s(struct flac_br *br, int n) {
    uint32_t u = fbr_read_u(br, n);
    if (n == 0 || n >= 32) return (int32_t)u;
    uint32_t sign = 1U << (n - 1);
    return (int32_t)((u ^ sign) - sign);
}

static inline uint32_t fbr_read_unary(struct flac_br *br) {
    uint32_t q = 0;
    for (;;) {
        if (br->bits == 0) {
            fbr_refill(br);
            if (br->bits == 0) return q;
        }
        uint64_t bit = (br->buf >> (br->bits - 1)) & 1ULL;
        br->bits--;
        if (bit) return q;
        q++;
    }
}

static inline void fbr_align_byte(struct flac_br *br) {
    int rem = br->bits & 7;
    if (rem) br->bits -= rem;
}

static uint64_t fbr_read_utf8(struct flac_br *br) {
    uint32_t b0 = fbr_read_u(br, 8);
    if ((b0 & 0x80U) == 0) return b0;
    int extra = 0;
    uint64_t v = 0;
    if ((b0 & 0xE0U) == 0xC0U) { extra = 1; v = b0 & 0x1FU; }
    else if ((b0 & 0xF0U) == 0xE0U) { extra = 2; v = b0 & 0x0FU; }
    else if ((b0 & 0xF8U) == 0xF0U) { extra = 3; v = b0 & 0x07U; }
    else if ((b0 & 0xFCU) == 0xF8U) { extra = 4; v = b0 & 0x03U; }
    else if ((b0 & 0xFEU) == 0xFCU) { extra = 5; v = b0 & 0x01U; }
    else if (b0 == 0xFEU) { extra = 6; v = 0; }
    for (int i = 0; i < extra; i++) {
        v = (v << 6) | (fbr_read_u(br, 8) & 0x3FU);
    }
    return v;
}

static int decode_residual(struct flac_br *br, uint32_t blocksize, uint32_t pred_order,
                           int32_t *out) {
    uint32_t method = fbr_read_u(br, 2);
    if (method > 1) return -1;
    int param_bits = (method == 0) ? 4 : 5;
    uint32_t esc   = (method == 0) ? 15U : 31U;

    uint32_t part_order = fbr_read_u(br, 4);
    uint32_t num_parts  = 1U << part_order;
    uint32_t part_len   = blocksize >> part_order;
    if (part_len == 0) return -1;

    uint32_t idx = pred_order;
    for (uint32_t p = 0; p < num_parts; p++) {
        uint32_t cnt = (p == 0) ? (part_len - pred_order) : part_len;
        uint32_t rp  = fbr_read_u(br, param_bits);
        if (rp == esc) {
            uint32_t raw_bits = fbr_read_u(br, 5);
            for (uint32_t i = 0; i < cnt && idx < blocksize; i++) {
                out[idx++] = (raw_bits == 0) ? 0 : fbr_read_s(br, (int)raw_bits);
            }
        } else {
            for (uint32_t i = 0; i < cnt && idx < blocksize; i++) {
                uint32_t q = fbr_read_unary(br);
                uint32_t r = (rp > 0) ? fbr_read_u(br, (int)rp) : 0;
                uint32_t u = (q << rp) | r;
                /* Zigzag decode: (u >> 1) ^ -(int32_t)(u & 1) */
                out[idx++] = (int32_t)((u >> 1) ^ (uint32_t)(-(int32_t)(u & 1U)));
            }
        }
    }
    return 0;
}

static int decode_subframe(struct flac_br *br, uint32_t blocksize, int bps, int32_t *out) {
    if (fbr_read_u(br, 1) != 0) return -1; /* mandatory zero bit */
    uint32_t type = fbr_read_u(br, 6);
    int wasted = 0;
    if (fbr_read_u(br, 1)) {
        wasted = (int)fbr_read_unary(br) + 1;
        bps -= wasted;
    }

    if (type == 0) { /* CONSTANT */
        int32_t v = fbr_read_s(br, bps);
        for (uint32_t i = 0; i < blocksize; i++) out[i] = v;
    } else if (type == 1) { /* VERBATIM */
        for (uint32_t i = 0; i < blocksize; i++) out[i] = fbr_read_s(br, bps);
    } else if (type >= 8 && type <= 12) { /* FIXED */
        uint32_t order = type - 8U;
        for (uint32_t i = 0; i < order; i++) out[i] = fbr_read_s(br, bps);
        if (decode_residual(br, blocksize, order, out) != 0) return -1;
        if (order == 1) {
            for (uint32_t i = 1; i < blocksize; i++) out[i] += out[i - 1];
        } else if (order == 2) {
            for (uint32_t i = 2; i < blocksize; i++) out[i] += 2 * out[i - 1] - out[i - 2];
        } else if (order == 3) {
            for (uint32_t i = 3; i < blocksize; i++) {
                out[i] += 3 * out[i - 1] - 3 * out[i - 2] + out[i - 3];
            }
        } else if (order == 4) {
            for (uint32_t i = 4; i < blocksize; i++) {
                out[i] += 4 * out[i - 1] - 6 * out[i - 2] + 4 * out[i - 3] - out[i - 4];
            }
        }
    } else if (type >= 32) { /* LPC */
        uint32_t order = (type & 31U) + 1U;
        for (uint32_t i = 0; i < order; i++) out[i] = fbr_read_s(br, bps);
        uint32_t qlp_prec = fbr_read_u(br, 4) + 1U;
        if (qlp_prec == 16) return -1;
        int32_t shift = fbr_read_s(br, 5);
        if (shift < 0) return -1;
        int32_t coeffs[32];
        for (uint32_t j = 0; j < order; j++) coeffs[j] = fbr_read_s(br, (int)qlp_prec);
        if (decode_residual(br, blocksize, order, out) != 0) return -1;
        for (uint32_t i = order; i < blocksize; i++) {
            int64_t sum = 0;
            for (uint32_t j = 0; j < order; j++) {
                sum += (int64_t)coeffs[j] * (int64_t)out[i - 1U - j];
            }
            out[i] += (int32_t)(sum >> shift);
        }
    } else {
        return -1;
    }

    if (wasted > 0) {
        for (uint32_t i = 0; i < blocksize; i++) out[i] <<= wasted;
    }
    return 0;
}

static const uint8_t k_flac_bits[8] = {0, 8, 12, 0, 16, 20, 24, 32};

int mvex_flac_decode_all(struct mvex_media_ctx *ctx) {
    const uint8_t *d = ctx->file_data;
    uint64_t sz = ctx->file_size;
    if (sz < 42 || knc_memcmp(d, "fLaC", 4) != 0) return -1;

    uint32_t si_rate = 0, si_ch = 0, si_bits = 0, max_bs = 4096;
    uint64_t si_total = 0;

    uint64_t pos = 4;
    int last_meta = 0;
    while (!last_meta && pos + 4 <= sz) {
        uint8_t hdr = d[pos];
        last_meta = (hdr & 0x80U) != 0;
        uint8_t btype = hdr & 0x7FU;
        uint32_t blen = ((uint32_t)d[pos + 1] << 16) | ((uint32_t)d[pos + 2] << 8) | d[pos + 3];
        pos += 4;
        if (pos + blen > sz) return -1;
        if (btype == 0 && blen >= 34) { /* STREAMINFO */
            max_bs = ((uint32_t)d[pos + 2] << 8) | d[pos + 3];
            uint32_t w0 = ((uint32_t)d[pos + 10] << 16) | ((uint32_t)d[pos + 11] << 8) | d[pos + 12];
            si_rate = w0 >> 4;
            si_ch   = ((w0 >> 1) & 7U) + 1U;
            si_bits = (((w0 & 1U) << 4) | (d[pos + 13] >> 4)) + 1U;
            si_total = ((uint64_t)(d[pos + 13] & 0x0FU) << 32) |
                       ((uint64_t)d[pos + 14] << 24) |
                       ((uint64_t)d[pos + 15] << 16) |
                       ((uint64_t)d[pos + 16] << 8)  |
                       (uint64_t)d[pos + 17];
        }
        pos += blen;
    }

    if (si_rate == 0 || si_ch == 0 || si_bits == 0) return -1;
    if (max_bs < 4096) max_bs = 4096;
    if (max_bs > 65536) max_bs = 65536;

    /* Allocate GDDR5 output planar float32 L/R (estimate if si_total == 0) */
    uint64_t cap_samples = (si_total > 0) ? si_total : (sz * 4ULL);
    if (cap_samples > 120000000ULL) cap_samples = 120000000ULL; /* cap ~42 min @ 48k (~960 MiB) */
    uint64_t pad_cap = (cap_samples + 65536ULL + 15ULL) & ~15ULL;

    ctx->pcm_l = (float *)knc_vram_alloc_media((size_t)(pad_cap * sizeof(float)));
    ctx->pcm_r = (float *)knc_vram_alloc_media((size_t)(pad_cap * sizeof(float)));
    /* Scratch per-frame 64-byte aligned int32 channel buffers */
    uint32_t bs_pad = (max_bs + 15U) & ~15U;
    int32_t *ch_buf[8];
    for (uint32_t c = 0; c < si_ch && c < 8; c++) {
        ch_buf[c] = (int32_t *)knc_vram_alloc_media((size_t)bs_pad * sizeof(int32_t));
        if (!ch_buf[c]) return -1;
    }
    if (!ctx->pcm_l || !ctx->pcm_r) return -1;

    struct flac_br br;
    fbr_init(&br, d, sz, pos);

    uint64_t out_pos = 0;
    uint32_t shift_to_32 = (si_bits < 32U) ? (32U - si_bits) : 0U;

    while (br.pos < br.size || br.bits >= 16) {
        /* Read 14-bit sync 0x3FFE + 1 reserved + 1 blocking strategy */
        fbr_refill(&br);
        if (br.bits < 16) break;
        uint32_t sync = fbr_read_u(&br, 14);
        if (sync != 0x3FFEU) break;
        (void)fbr_read_u(&br, 2); /* reserved + blocking strategy */

        uint32_t bs_code = fbr_read_u(&br, 4);
        uint32_t sr_code = fbr_read_u(&br, 4);
        uint32_t ch_code = fbr_read_u(&br, 4);
        uint32_t bp_code = fbr_read_u(&br, 3);
        (void)fbr_read_u(&br, 1); /* reserved */

        (void)fbr_read_utf8(&br); /* frame or sample number */

        uint32_t bs = 0;
        if (bs_code == 1) bs = 192;
        else if (bs_code >= 2 && bs_code <= 5) bs = 576U << (bs_code - 2U);
        else if (bs_code == 6) bs = fbr_read_u(&br, 8) + 1U;
        else if (bs_code == 7) bs = fbr_read_u(&br, 16) + 1U;
        else if (bs_code >= 8) bs = 256U << (bs_code - 8U);
        else break;

        if (sr_code == 12) (void)fbr_read_u(&br, 8);
        else if (sr_code == 13 || sr_code == 14) (void)fbr_read_u(&br, 16);

        (void)fbr_read_u(&br, 8); /* header CRC-8 */

        uint32_t nch = (ch_code < 8U) ? (ch_code + 1U) : 2U;
        uint32_t bps = (bp_code == 0) ? si_bits : k_flac_bits[bp_code];
        if (bps == 0) bps = si_bits;
        if (bs > bs_pad || nch > 8) break;

        int ok = 1;
        for (uint32_t c = 0; c < nch; c++) {
            int sub_bps = (int)bps;
            if ((ch_code == 8U && c == 1U) ||   /* Left-Side: side has bps+1 */
                (ch_code == 9U && c == 0U) ||   /* Right-Side: side has bps+1 */
                (ch_code == 10U && c == 1U)) {  /* Mid-Side: side has bps+1 */
                sub_bps++;
            }
            if (decode_subframe(&br, bs, sub_bps, ch_buf[c]) != 0) {
                ok = 0;
                break;
            }
        }
        if (!ok) break;

        fbr_align_byte(&br);
        (void)fbr_read_u(&br, 16); /* frame footer CRC-16 */

        /* Pad to multiple of 16 for 512-bit MVEX decorrelation + float32 conversion */
        uint32_t bs16 = (bs + 15U) & ~15U;
        for (uint32_t c = 0; c < nch && c < 2; c++) {
            for (uint32_t i = bs; i < bs16; i++) ch_buf[c][i] = 0;
        }

        /* 512-bit KNC MVEX-ASM stereo decorrelation! */
        if (ch_code == 8U) {
            mvex_flac_decorrelate(ch_buf[0], ch_buf[1], bs16, 1U);
            ctx->mvex_ops_accum += (bs16 >> 4) * 4ULL;
        } else if (ch_code == 9U) {
            mvex_flac_decorrelate(ch_buf[0], ch_buf[1], bs16, 2U);
            ctx->mvex_ops_accum += (bs16 >> 4) * 4ULL;
        } else if (ch_code == 10U) {
            mvex_flac_decorrelate(ch_buf[0], ch_buf[1], bs16, 3U);
            ctx->mvex_ops_accum += (bs16 >> 4) * 10ULL;
        }

        /* Left-align to 32-bit signed and convert via 512-bit MVEX-ASM mvex_pcm_s32_to_f32! */
        if (out_pos + bs16 > pad_cap) break;
        uint32_t sh = (bps < 32U) ? (32U - bps) : shift_to_32;
        if (sh > 0) {
            for (uint32_t i = 0; i < bs16; i++) {
                ch_buf[0][i] <<= sh;
                if (nch >= 2) ch_buf[1][i] <<= sh;
            }
        }

        /* Write into aligned 16-sample-aligned temp if out_pos isn't 16-aligned */
        if ((out_pos & 15ULL) == 0) {
            mvex_pcm_s32_to_f32(ch_buf[0], ctx->pcm_l + out_pos, bs16);
            mvex_pcm_s32_to_f32((nch >= 2) ? ch_buf[1] : ch_buf[0], ctx->pcm_r + out_pos, bs16);
        } else {
            /* Use stack 64B-aligned chunk copy (still MVEX converted!) */
            static float tmp_l[65536] __attribute__((aligned(64)));
            static float tmp_r[65536] __attribute__((aligned(64)));
            mvex_pcm_s32_to_f32(ch_buf[0], tmp_l, bs16);
            mvex_pcm_s32_to_f32((nch >= 2) ? ch_buf[1] : ch_buf[0], tmp_r, bs16);
            knc_memcpy_small(ctx->pcm_l + out_pos, tmp_l, (size_t)bs * sizeof(float));
            knc_memcpy_small(ctx->pcm_r + out_pos, tmp_r, (size_t)bs * sizeof(float));
        }
        ctx->mvex_ops_accum += (bs16 >> 4) * 6ULL;
        out_pos += bs;
    }

    if (out_pos == 0) return -1;
    ctx->fmt                = MVEX_FMT_FLAC;
    ctx->has_video          = 0;
    ctx->has_audio          = 1;
    ctx->audio_rate         = si_rate;
    ctx->audio_ch           = si_ch;
    ctx->audio_bits         = si_bits;
    ctx->total_audio_frames = out_pos;
    knc_strncpy_z(ctx->desc, "FLAC Lossless (From-Scratch KNC MVEX Decorrelate + DSP)", sizeof(ctx->desc));
    return 0;
}
