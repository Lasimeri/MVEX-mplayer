/*
 * knc/hevc/hevc_cabac.c -- ITU-T H.265 §9.3 CABAC Arithmetic Decoding Engine.
 * Zero libc, zero x87; 9-bit ivlOffset aligned to bits [16:8] with clean 8-bit refill buffer [7:0].
 */
#include "hevc.h"
#include "hevc_tables.h"

static inline int clip3(int lo, int hi, int v) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

void hevc_cabac_init(struct hevc_cabac *c, const uint8_t *buf, const uint8_t *end,
                     int slice_type, int slice_qp_y, int cabac_init_flag) {
    int init_type;
    if (slice_type == HEVC_SLICE_I) {
        init_type = 0;
    } else if (slice_type == HEVC_SLICE_P) {
        init_type = cabac_init_flag ? 2 : 1;
    } else {
        init_type = cabac_init_flag ? 1 : 2;
    }

    int qp = clip3(0, 51, slice_qp_y);
    const uint8_t *init_tbl = hevc_cabac_init_val[init_type];
    for (int i = 0; i < CTX_NUM_TOTAL; i++) {
        int iv = (int)init_tbl[i];
        int slope_idx  = iv >> 4;
        int offset_idx = iv & 15;
        int m = slope_idx * 5 - 45;
        int n = (offset_idx << 3) - 16;
        int pre = clip3(1, 126, ((m * qp) >> 4) + n);
        int mps = (pre <= 63) ? 0 : 1;
        int st  = mps ? (pre - 64) : (63 - pre);
        c->ctx[i] = (uint8_t)((st << 1) | mps);
    }

    /* §9.3.2.5: ivlCurrRange = 510, ivlOffset = read_bits(9) aligned in bits [16:8];
     * low bits [7:1] hold the remaining 7 bits of b1 (bits_left = 7). */
    c->buf = buf;
    c->end = end;
    c->ivl_range = 510U;
    uint32_t b0 = (c->buf < c->end) ? (uint32_t)(*c->buf++) : 0U;
    uint32_t b1 = (c->buf < c->end) ? (uint32_t)(*c->buf++) : 0U;
    c->ivl_offset = ((b0 << 8) | b1) << 1;
    c->bits_left  = 7;
}

__attribute__((noinline))
int hevc_cabac_decode_lps(struct hevc_cabac *c, int ctx_idx, uint32_t range_sh,
                          uint32_t lps_range, uint32_t pstate, uint32_t mps) {
    int bin = (int)(1U ^ mps);
    uint32_t offset = c->ivl_offset - range_sh;
    uint32_t range  = lps_range;
    if (pstate == 0U) mps ^= 1U;
    pstate = (uint32_t)hevc_trans_idx_lps[pstate];
    c->ctx[ctx_idx] = (uint8_t)((pstate << 1) | mps);

    int sh = (int)hevc_renorm_tab[range];
    range <<= sh;
    int bl = c->bits_left - sh;
    if (bl > 0) {
        offset <<= sh;
        c->bits_left = bl;
    } else {
        int first = c->bits_left;
        int rem   = sh - first;
        offset = (offset << first) | ((c->buf < c->end) ? (uint32_t)(*c->buf++) : 0U);
        offset <<= rem;
        c->bits_left = 8 - rem;
    }
    c->ivl_range  = range;
    c->ivl_offset = offset;
    return bin;
}
