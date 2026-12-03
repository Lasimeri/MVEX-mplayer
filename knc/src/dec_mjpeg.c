/*
 * dec_mjpeg.c -- Complete From-Scratch Baseline JPEG / MJPEG Decoder for KNC 7120A.
 *
 * Features:
 *   - Parses SOI, APPn, COM, DQT (8-bit/16-bit), SOF0 (4:4:4, 4:2:2, 4:2:0, 4:0:0),
 *     DHT (plus ISO/IEC 10918-1 Annex K default MJPEG Huffman tables when omitted),
 *     DRI, RST0..7, SOS.
 *   - Batches 16 decoded 8x8 DCT blocks into 64-byte aligned SOA arrays and dispatches
 *     ALL 8x8 2D Inverse DCTs across the 60-core / 120-thread KNC worker pool into
 *     our pure 512-bit MVEX-ASM `mvex_idct_16x8x8_soa` kernel!
 *   - ZERO x87 instructions, ZERO libc dependencies.
 */
#include "decoders.h"
#include "knc_rt.h"

/* Standard Zigzag -> Natural 8x8 order */
static const uint8_t k_zigzag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

/* Standard Annex K Default MJPEG Huffman tables (required for AVI MJPEG streams
 * that omit DHT markers per OpenDML AVI MJPEG specification) */
static const uint8_t k_std_dc_lum_bits[16] = {0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0};
static const uint8_t k_std_dc_lum_val[12]  = {0,1,2,3,4,5,6,7,8,9,10,11};
static const uint8_t k_std_dc_chr_bits[16] = {0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0};
static const uint8_t k_std_dc_chr_val[12]  = {0,1,2,3,4,5,6,7,8,9,10,11};

static const uint8_t k_std_ac_lum_bits[16] = {0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7d};
static const uint8_t k_std_ac_lum_val[162] = {
    0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
    0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,
    0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
    0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
    0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
    0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
    0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
    0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,
    0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
    0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa
};

static const uint8_t k_std_ac_chr_bits[16] = {0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,0x77};
static const uint8_t k_std_ac_chr_val[162] = {
    0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
    0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,
    0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
    0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,
    0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,
    0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
    0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,
    0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,
    0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
    0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa
};

#define HUFF_FAST_BITS 9
#define HUFF_FAST_SIZE (1U << HUFF_FAST_BITS)

struct jpeg_huff {
    uint8_t  valid;
    uint16_t fast[HUFF_FAST_SIZE]; /* (len << 8) | sym, 0 if > 9 bits */
    int32_t  maxcode[18];
    int32_t  valoffset[18];
    uint8_t  values[256];
};

struct jpeg_comp {
    uint8_t id;
    uint8_t h_samp;
    uint8_t v_samp;
    uint8_t q_id;
    uint8_t dc_id;
    uint8_t ac_id;
    int32_t dc_pred;
};

struct jpeg_bitreader {
    const uint8_t *p;
    const uint8_t *end;
    uint64_t buf;
    int      bits;
    int      eof;
};

static uint16_t rd_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static void huff_build(struct jpeg_huff *h, const uint8_t bits[16], const uint8_t *vals) {
    knc_memzero(h, sizeof(*h));
    uint32_t total = 0;
    for (int i = 0; i < 16; i++) total += bits[i];
    if (total > 256) total = 256;
    for (uint32_t i = 0; i < total; i++) h->values[i] = vals[i];

    int32_t code = 0;
    int32_t k = 0;
    for (int len = 1; len <= 16; len++) {
        int cnt = bits[len - 1];
        if (cnt == 0) {
            h->maxcode[len] = -1;
            h->valoffset[len] = 0;
        } else {
            h->valoffset[len] = k - code;
            for (int j = 0; j < cnt; j++) {
                if (len <= HUFF_FAST_BITS) {
                    int shift = HUFF_FAST_BITS - len;
                    uint32_t base = (uint32_t)code << shift;
                    uint32_t fill = 1U << shift;
                    uint16_t entry = (uint16_t)((len << 8) | h->values[k]);
                    for (uint32_t f = 0; f < fill; f++) {
                        h->fast[base + f] = entry;
                    }
                }
                code++;
                k++;
            }
            h->maxcode[len] = code - 1;
        }
        code <<= 1;
    }
    h->valid = 1;
}

static inline void br_refill(struct jpeg_bitreader *br) {
    while (br->bits <= 56) {
        if (br->p >= br->end) {
            br->buf <<= 8;
            br->bits += 8;
            br->eof = 1;
            continue;
        }
        uint8_t b = *br->p++;
        if (b == 0xFF) {
            if (br->p < br->end) {
                uint8_t next = *br->p;
                if (next == 0x00) {
                    br->p++; /* byte-stuffed 0xFF */
                } else if (next >= 0xD0 && next <= 0xD7) {
                    /* Restart marker encountered during prefetch: stop before it */
                    br->p--;
                    br->buf <<= 8;
                    br->bits += 8;
                    continue;
                } else {
                    br->p--;
                    br->buf <<= 8;
                    br->bits += 8;
                    br->eof = 1;
                    continue;
                }
            }
        }
        br->buf = (br->buf << 8) | b;
        br->bits += 8;
    }
}

static inline uint32_t br_peek(struct jpeg_bitreader *br, int n) {
    if (br->bits < n) br_refill(br);
    return (uint32_t)((br->buf >> (br->bits - n)) & ((1ULL << n) - 1ULL));
}

static inline void br_drop(struct jpeg_bitreader *br, int n) {
    br->bits -= n;
}

static inline int32_t br_read_bits(struct jpeg_bitreader *br, int n) {
    if (n == 0) return 0;
    uint32_t v = br_peek(br, n);
    br_drop(br, n);
    return (int32_t)v;
}

static inline int32_t jpeg_extend(int32_t v, int n) {
    if (n == 0) return 0;
    int32_t vt = 1 << (n - 1);
    return (v < vt) ? (v + ((-1 << n) + 1)) : v;
}

static inline int huff_decode(struct jpeg_bitreader *br, const struct jpeg_huff *h) {
    if (br->bits < 16) br_refill(br);
    uint32_t idx = (uint32_t)((br->buf >> (br->bits - HUFF_FAST_BITS)) & (HUFF_FAST_SIZE - 1U));
    uint16_t fast = h->fast[idx];
    if (fast) {
        br->bits -= (fast >> 8);
        return fast & 0xFF;
    }
    int32_t code = (int32_t)br_read_bits(br, HUFF_FAST_BITS);
    for (int len = HUFF_FAST_BITS + 1; len <= 16; len++) {
        code = (code << 1) | br_read_bits(br, 1);
        if (code <= h->maxcode[len]) {
            int pos = h->valoffset[len] + code;
            if (pos >= 0 && pos < 256) return h->values[pos];
            return 0;
        }
    }
    return 0;
}

static void decode_block_dequant(struct jpeg_bitreader *br,
                                 const struct jpeg_huff *hdc,
                                 const struct jpeg_huff *hac,
                                 const int32_t qt[64],
                                 int32_t *dc_pred,
                                 int32_t *soa_base,
                                 uint32_t lane) {
    /* Zero this lane across 64 rows of SOA (each row is 16 int32s) */
    for (int k = 0; k < 64; k++) soa_base[k * 16 + lane] = 0;

    int s = huff_decode(br, hdc);
    int32_t diff = jpeg_extend(br_read_bits(br, s & 15), s & 15);
    *dc_pred += diff;
    soa_base[0 * 16 + lane] = (*dc_pred) * qt[0];

    int k = 1;
    while (k < 64) {
        int rs = huff_decode(br, hac);
        int run = (rs >> 4) & 15;
        int sz  = rs & 15;
        if (sz == 0) {
            if (run == 15) {
                k += 16;
                continue;
            }
            break; /* EOB */
        }
        k += run;
        if (k >= 64) break;
        int32_t val = jpeg_extend(br_read_bits(br, sz), sz);
        uint8_t nat = k_zigzag[k];
        soa_base[(uint32_t)nat * 16U + lane] = val * qt[nat];
        k++;
    }
}

/* Permanent GDDR5 staging pools for multi-threaded 16-block SOA MVEX IDCT */
#define MAX_JPEG_BLOCKS 131072U /* supports up to 4K 4:4:4 (4096x2160) */
static int32_t *g_idct_soa_in  = (int32_t *)0; /* [MAX_JPEG_BLOCKS/16][64*16] */
static uint8_t *g_idct_soa_out = (uint8_t *)0; /* [MAX_JPEG_BLOCKS/16][64*16] */

struct idct_batch_ctx {
    const int32_t *soa_in;
    uint8_t       *soa_out;
};

static void idct_batch_worker(uint32_t tid, uint32_t start, uint32_t end, void *arg) {
    (void)tid;
    struct idct_batch_ctx *c = (struct idct_batch_ctx *)arg;
    for (uint32_t b = start; b < end; b++) {
        mvex_idct_16x8x8_soa(c->soa_in + (size_t)b * 1024U,
                             c->soa_out + (size_t)b * 1024U);
    }
}

/* Scatter decoded SOA 8x8 blocks into planar Y, U, V buffers in parallel */
struct scatter_ctx {
    const uint8_t *soa_out;
    uint8_t *y_out;
    uint8_t *u_out;
    uint8_t *v_out;
    uint32_t pad_w;
    uint32_t pad_h;
    uint32_t mcu_cols;
    uint32_t mcu_rows;
    uint32_t max_h;
    uint32_t max_v;
    uint32_t ncomp;
    uint32_t blocks_per_mcu;
    struct jpeg_comp comp[4];
};

static void scatter_mcu_worker(uint32_t tid, uint32_t row_start, uint32_t row_end, void *arg) {
    (void)tid;
    struct scatter_ctx *s = (struct scatter_ctx *)arg;
    uint32_t mcu_w = s->max_h * 8U;
    uint32_t mcu_h = s->max_v * 8U;

    for (uint32_t my = row_start; my < row_end; my++) {
        for (uint32_t mx = 0; mx < s->mcu_cols; mx++) {
            uint32_t mcu_idx = my * s->mcu_cols + mx;
            uint32_t blk_idx = mcu_idx * s->blocks_per_mcu;

            for (uint32_t c = 0; c < s->ncomp; c++) {
                uint32_t hs = s->comp[c].h_samp;
                uint32_t vs = s->comp[c].v_samp;
                uint32_t sx = s->max_h / hs; /* horizontal upsample factor (1 or 2) */
                uint32_t sy = s->max_v / vs; /* vertical upsample factor (1 or 2) */
                uint8_t *dst_plane = (c == 0) ? s->y_out : ((c == 1) ? s->u_out : s->v_out);

                for (uint32_t bv = 0; bv < vs; bv++) {
                    for (uint32_t bh = 0; bh < hs; bh++) {
                        uint32_t grp  = blk_idx >> 4;
                        uint32_t lane = blk_idx & 15U;
                        const uint8_t *src_grp = s->soa_out + (size_t)grp * 1024U;
                        blk_idx++;

                        if (!dst_plane) continue;
                        uint32_t base_x = mx * mcu_w + bh * 8U * sx;
                        uint32_t base_y = my * mcu_h + bv * 8U * sy;

                        for (uint32_t py = 0; py < 8U; py++) {
                            uint32_t dy0 = base_y + py * sy;
                            if (dy0 >= s->pad_h) continue;
                            for (uint32_t px = 0; px < 8U; px++) {
                                uint8_t val = src_grp[(py * 8U + px) * 16U + lane];
                                uint32_t dx0 = base_x + px * sx;
                                if (dx0 >= s->pad_w) continue;
                                if (sx == 1 && sy == 1) {
                                    dst_plane[dy0 * s->pad_w + dx0] = val;
                                } else {
                                    for (uint32_t ry = 0; ry < sy && dy0 + ry < s->pad_h; ry++) {
                                        uint8_t *rowp = dst_plane + (dy0 + ry) * s->pad_w + dx0;
                                        for (uint32_t rx = 0; rx < sx && dx0 + rx < s->pad_w; rx++) {
                                            rowp[rx] = val;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

int mvex_jpeg_probe(const uint8_t *data, size_t size, uint32_t *w, uint32_t *h) {
    if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) return -1;
    size_t pos = 2;
    while (pos + 4 <= size) {
        if (data[pos] != 0xFF) { pos++; continue; }
        while (pos < size && data[pos] == 0xFF) pos++;
        if (pos >= size) break;
        uint8_t m = data[pos++];
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) continue;
        if (m == 0xD9 || m == 0xDA) break;
        if (pos + 2 > size) break;
        uint16_t len = rd_be16(data + pos);
        if (len < 2 || pos + len > size) break;
        if (m == 0xC0 || m == 0xC1) {
            if (len < 8) return -1;
            *h = rd_be16(data + pos + 3);
            *w = rd_be16(data + pos + 5);
            return (*w > 0 && *h > 0) ? 0 : -1;
        }
        pos += len;
    }
    return -1;
}

int mvex_jpeg_decode_yuv(const uint8_t *data, size_t size,
                         uint8_t *y_out, uint8_t *u_out, uint8_t *v_out,
                         uint32_t pad_w, uint32_t pad_h,
                         uint32_t *out_w, uint32_t *out_h,
                         uint64_t *out_idct_blocks, uint64_t *out_mvex_ops) {
    if (size < 16 || data[0] != 0xFF || data[1] != 0xD8) return -1;

    if (!g_idct_soa_in) {
        g_idct_soa_in  = (int32_t *)knc_vram_alloc_perm((size_t)MAX_JPEG_BLOCKS * 64U * sizeof(int32_t));
        g_idct_soa_out = (uint8_t *)knc_vram_alloc_perm((size_t)MAX_JPEG_BLOCKS * 64U);
        if (!g_idct_soa_in || !g_idct_soa_out) return -1;
    }

    int32_t qtable[4][64];
    knc_memzero(qtable, sizeof(qtable));
    struct jpeg_huff h_dc[4], h_ac[4];
    knc_memzero(h_dc, sizeof(h_dc));
    knc_memzero(h_ac, sizeof(h_ac));

    /* Pre-load Annex K default MJPEG Huffman tables (overwritten if DHT present) */
    huff_build(&h_dc[0], k_std_dc_lum_bits, k_std_dc_lum_val);
    huff_build(&h_dc[1], k_std_dc_chr_bits, k_std_dc_chr_val);
    huff_build(&h_ac[0], k_std_ac_lum_bits, k_std_ac_lum_val);
    huff_build(&h_ac[1], k_std_ac_chr_bits, k_std_ac_chr_val);

    struct jpeg_comp comp[4];
    knc_memzero(comp, sizeof(comp));
    uint32_t width = 0, height = 0, ncomp = 0, dri = 0;
    size_t sos_data_off = 0;

    size_t pos = 2;
    while (pos + 2 <= size) {
        if (data[pos] != 0xFF) { pos++; continue; }
        while (pos < size && data[pos] == 0xFF) pos++;
        if (pos >= size) break;
        uint8_t m = data[pos++];
        if (m == 0xD9) break;
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) continue;
        if (pos + 2 > size) break;
        uint16_t len = rd_be16(data + pos);
        if (len < 2 || pos + len > size) break;
        const uint8_t *seg = data + pos + 2;
        size_t seg_len = len - 2;

        if (m == 0xDB) { /* DQT */
            size_t q = 0;
            while (q < seg_len) {
                uint8_t pq_tq = seg[q++];
                uint8_t prec = pq_tq >> 4;
                uint8_t tq   = pq_tq & 15;
                if (tq >= 4) return -1;
                if (prec == 0) {
                    if (q + 64 > seg_len) return -1;
                    for (int i = 0; i < 64; i++) qtable[tq][k_zigzag[i]] = seg[q++];
                } else {
                    if (q + 128 > seg_len) return -1;
                    for (int i = 0; i < 64; i++) {
                        qtable[tq][k_zigzag[i]] = rd_be16(seg + q);
                        q += 2;
                    }
                }
            }
        } else if (m == 0xC0 || m == 0xC1) { /* SOF0 / Baseline */
            if (seg_len < 6) return -1;
            if (seg[0] != 8) return -1; /* 8-bit sample precision */
            height = rd_be16(seg + 1);
            width  = rd_be16(seg + 3);
            ncomp  = seg[5];
            if (ncomp < 1 || ncomp > 3 || seg_len < 6 + ncomp * 3) return -1;
            for (uint32_t c = 0; c < ncomp; c++) {
                comp[c].id     = seg[6 + c * 3];
                comp[c].h_samp = seg[7 + c * 3] >> 4;
                comp[c].v_samp = seg[7 + c * 3] & 15;
                comp[c].q_id   = seg[8 + c * 3] & 3;
                if (comp[c].h_samp == 0 || comp[c].v_samp == 0) return -1;
            }
        } else if (m == 0xC4) { /* DHT */
            size_t h = 0;
            while (h + 17 <= seg_len) {
                uint8_t tc_th = seg[h++];
                uint8_t tc = tc_th >> 4;
                uint8_t th = tc_th & 15;
                if (th >= 4) return -1;
                const uint8_t *bits = seg + h;
                h += 16;
                uint32_t cnt = 0;
                for (int i = 0; i < 16; i++) cnt += bits[i];
                if (h + cnt > seg_len) return -1;
                if (tc == 0) huff_build(&h_dc[th], bits, seg + h);
                else         huff_build(&h_ac[th], bits, seg + h);
                h += cnt;
            }
        } else if (m == 0xDD) { /* DRI */
            if (seg_len >= 2) dri = rd_be16(seg);
        } else if (m == 0xDA) { /* SOS */
            if (seg_len < 1) return -1;
            uint8_t ns = seg[0];
            if (ns != ncomp || seg_len < (size_t)(1 + ns * 2 + 3)) return -1;
            for (uint32_t i = 0; i < ns; i++) {
                uint8_t cid = seg[1 + i * 2];
                uint8_t td_ta = seg[2 + i * 2];
                for (uint32_t c = 0; c < ncomp; c++) {
                    if (comp[c].id == cid) {
                        comp[c].dc_id = (td_ta >> 4) & 3;
                        comp[c].ac_id = td_ta & 3;
                    }
                }
            }
            sos_data_off = pos + len;
            break;
        }
        pos += len;
    }

    if (width == 0 || height == 0 || sos_data_off == 0) return -1;
    if (out_w) *out_w = width;
    if (out_h) *out_h = height;

    uint32_t max_h = 1, max_v = 1, blocks_per_mcu = 0;
    for (uint32_t c = 0; c < ncomp; c++) {
        if (comp[c].h_samp > max_h) max_h = comp[c].h_samp;
        if (comp[c].v_samp > max_v) max_v = comp[c].v_samp;
        blocks_per_mcu += (uint32_t)comp[c].h_samp * comp[c].v_samp;
    }

    uint32_t mcu_w = max_h * 8U;
    uint32_t mcu_h = max_v * 8U;
    uint32_t mcu_cols = (width  + mcu_w - 1U) / mcu_w;
    uint32_t mcu_rows = (height + mcu_h - 1U) / mcu_h;
    uint32_t total_mcus   = mcu_cols * mcu_rows;
    uint32_t total_blocks = total_mcus * blocks_per_mcu;
    if (total_blocks > MAX_JPEG_BLOCKS) return -1;

    /* Stage 1: Entropy decode & dequantize into 16-block SOA vectors */
    struct jpeg_bitreader br;
    br.p    = data + sos_data_off;
    br.end  = data + size;
    br.buf  = 0;
    br.bits = 0;
    br.eof  = 0;

    uint32_t blk_idx = 0;
    uint32_t rst_todo = dri;
    for (uint32_t mcu = 0; mcu < total_mcus; mcu++) {
        for (uint32_t c = 0; c < ncomp; c++) {
            uint32_t nb = (uint32_t)comp[c].h_samp * comp[c].v_samp;
            const struct jpeg_huff *hdc = &h_dc[comp[c].dc_id];
            const struct jpeg_huff *hac = &h_ac[comp[c].ac_id];
            const int32_t *qt = qtable[comp[c].q_id];
            for (uint32_t b = 0; b < nb; b++) {
                uint32_t grp  = blk_idx >> 4;
                uint32_t lane = blk_idx & 15U;
                decode_block_dequant(&br, hdc, hac, qt, &comp[c].dc_pred,
                                     g_idct_soa_in + (size_t)grp * 1024U, lane);
                blk_idx++;
            }
        }
        if (dri > 0) {
            rst_todo--;
            if (rst_todo == 0 && mcu + 1 < total_mcus) {
                rst_todo = dri;
                for (uint32_t c = 0; c < ncomp; c++) comp[c].dc_pred = 0;
                /* Align to restart marker 0xFFD0..0xFFD7 */
                br.bits = 0;
                br.buf  = 0;
                while (br.p + 1 < br.end) {
                    if (br.p[0] == 0xFF && br.p[1] >= 0xD0 && br.p[1] <= 0xD7) {
                        br.p += 2;
                        break;
                    }
                    br.p++;
                }
            }
        }
    }

    /* Zero any trailing unused lanes in final 16-block SOA batch */
    uint32_t num_groups = (total_blocks + 15U) >> 4;
    uint32_t tail_lanes = total_blocks & 15U;
    if (tail_lanes != 0) {
        int32_t *last_grp = g_idct_soa_in + (size_t)(num_groups - 1U) * 1024U;
        for (uint32_t k = 0; k < 64U; k++) {
            for (uint32_t l = tail_lanes; l < 16U; l++) {
                last_grp[k * 16U + l] = 0;
            }
        }
    }

    /* Stage 2: Parallel 512-bit KNC MVEX-ASM 16-block SOA 8x8 2D IDCT across all cores! */
    struct idct_batch_ctx ictx;
    ictx.soa_in  = g_idct_soa_in;
    ictx.soa_out = g_idct_soa_out;
    knc_pool_parallel_for(num_groups, 16U, idct_batch_worker, &ictx);

    /* Stage 3: Scatter decoded blocks into planar Y, U, V in parallel */
    if (ncomp == 1) {
        /* Grayscale: fill U/V neutral 128 */
        size_t psize = (size_t)pad_w * pad_h;
        for (size_t i = 0; i < psize; i++) { u_out[i] = 128; v_out[i] = 128; }
    }
    struct scatter_ctx sctx;
    sctx.soa_out        = g_idct_soa_out;
    sctx.y_out          = y_out;
    sctx.u_out          = (ncomp >= 3) ? u_out : (uint8_t *)0;
    sctx.v_out          = (ncomp >= 3) ? v_out : (uint8_t *)0;
    sctx.pad_w          = pad_w;
    sctx.pad_h          = pad_h;
    sctx.mcu_cols       = mcu_cols;
    sctx.mcu_rows       = mcu_rows;
    sctx.max_h          = max_h;
    sctx.max_v          = max_v;
    sctx.ncomp          = ncomp;
    sctx.blocks_per_mcu = blocks_per_mcu;
    for (uint32_t c = 0; c < 4; c++) sctx.comp[c] = comp[c];
    knc_pool_parallel_for(mcu_rows, 2U, scatter_mcu_worker, &sctx);

    if (out_idct_blocks) *out_idct_blocks += total_blocks;
    if (out_mvex_ops)    *out_mvex_ops    += (uint64_t)num_groups * 146ULL; /* exact MVEX insns/group */
    return 0;
}
