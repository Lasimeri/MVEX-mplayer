/*
 * knc/hevc/hevc_dsp.c -- From-Scratch ITU-T H.265 Main & Main 10 DSP Reference + MVEX Hooks.
 *
 * Implements bit-exact:
 *   - §8.4.4.2 Intra Prediction (Planar, DC, 33 Angular, reference substitution & filtering)
 *   - §8.5.3.3 Inter Prediction (8-tap Luma qpel, 4-tap Chroma epel, uni/bi-pred)
 *   - §8.6.2-§8.6.4 Transform Skip, 4x4 DST, 4/8/16/32 DCT + Residual Add
 *   - §8.7.2 In-Loop Deblocking Filter (vertical & horizontal 8x8 edges, luma + chroma)
 *   - §8.7.3 Sample Adaptive Offset (Band Offset & 4-class Edge Offset)
 *
 * Strictly ZERO libc, ZERO x87, ZERO scalar floats!
 */
#include "hevc.h"
#include "hevc_tables.h"

#ifdef HEVC_HOST_TEST
#include <string.h>
#define hevc_memcpy(d, s, n) memcpy((d), (s), (n))
#else
#include "knc_rt.h"
#include "mvex_kernels.h"
#define hevc_memcpy(d, s, n) mvex_memcpy_aligned((d), (s), (n))
#endif

static inline int clip3(int lo, int hi, int v) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}
static inline int iabs(int v) { return (v < 0) ? -v : v; }

/* Check if (xNb, yNb) in LUMA coordinates is available for intra prediction (§6.4.1 exact 4x4 TU order!) */
static inline int intra_ref_avail(const struct hevc_dec *dec, int c_idx, int xNbY, int yNbY) {
    const struct hevc_sps *sps = &dec->sps;
    if (xNbY < 0 || yNbY < 0 || xNbY >= sps->width || yNbY >= sps->height) return 0;
    const uint8_t *tab = (c_idx == 0) ? dec->tu_avail_y : dec->tu_avail_c;
    return tab[(yNbY >> 2) * sps->min_pu_w + (xNbY >> 2)] ? 1 : 0;
}

/* =========================================================================
 * §8.4.4.2 INTRA SAMPLE PREDICTION (Unified 8-bit & 10-bit, Luma & Chroma)
 * ========================================================================= */
static void intra_pred_core(struct hevc_dec *dec, int c_idx, int x0, int y0, int log2_sz, int mode) {
    const struct hevc_sps *sps = &dec->sps;
    int n = 1 << log2_sz;
    int bd = (c_idx == 0) ? sps->bit_depth_y : sps->bit_depth_c;
    int max_pel = (1 << bd) - 1;
    int shift_c = (c_idx == 0) ? 0 : 1;

    uint16_t *plane = (c_idx == 0) ? dec->cur_pic->y : ((c_idx == 1) ? dec->cur_pic->u : dec->cur_pic->v);
    int stride = (c_idx == 0) ? dec->cur_pic->stride_y : dec->cur_pic->stride_c;
    uint16_t *dst = plane + y0 * stride + x0;

    /* Reference ring: left[0..2*n-1] = p[-1][0..2n-1], top[0..2*n-1] = p[0..2n-1][-1], top_left = p[-1][-1] */
    uint16_t left[96] __attribute__((aligned(64)));
    uint16_t top[96]  __attribute__((aligned(64)));
    uint16_t top_left;
    int step_g = (c_idx == 0) ? 4 : 2; /* edge_v availability granularity in component samples */

    if (x0 > 0 && y0 > 0) {
        /* Fast interior path (>98% of all TUs): left[0..n-1], top_left, top[0..n-1] are ALWAYS
         * available in Z-scan order! Only left[n..2n-1] and top[n..2n-1] need availability checks! */
        top_left = plane[(y0 - 1) * stride + (x0 - 1)];
        const uint16_t *lp = plane + y0 * stride + (x0 - 1);
        for (int y = 0; y < n; y++) { left[y] = *lp; lp += stride; }
        uint16_t l_last = left[n - 1];
        for (int y = n; y < 2 * n; y += step_g) {
            if (intra_ref_avail(dec, c_idx, (x0 - 1) << shift_c, (y0 + y) << shift_c)) {
                for (int dy = 0; dy < step_g; dy++) { left[y + dy] = *lp; lp += stride; }
                l_last = left[y + step_g - 1];
            } else {
                for (int k = y; k < 2 * n; k++) left[k] = l_last;
                break;
            }
        }
        const uint16_t *tp = plane + (y0 - 1) * stride + x0;
        for (int x = 0; x < n; x++) top[x] = tp[x];
        uint16_t t_last = top[n - 1];
        for (int x = n; x < 2 * n; x += step_g) {
            if (intra_ref_avail(dec, c_idx, (x0 + x) << shift_c, (y0 - 1) << shift_c)) {
                for (int dx = 0; dx < step_g; dx++) top[x + dx] = tp[x + dx];
                t_last = top[x + step_g - 1];
            } else {
                for (int k = x; k < 2 * n; k++) top[k] = t_last;
                break;
            }
        }
    } else {
        uint8_t av_l[64], av_t[64], av_tl;
        int any_avail = 0;
        for (int y = 0; y < 2 * n; y += step_g) {
            int xY = (x0 - 1) << shift_c;
            int yY = (y0 + y) << shift_c;
            if (intra_ref_avail(dec, c_idx, xY, yY)) {
                any_avail = 1;
                for (int dy = 0; dy < step_g; dy++) {
                    left[y + dy] = plane[(y0 + y + dy) * stride + (x0 - 1)];
                    av_l[y + dy] = 1;
                }
            } else {
                for (int dy = 0; dy < step_g; dy++) av_l[y + dy] = 0;
            }
        }
        if (intra_ref_avail(dec, c_idx, (x0 - 1) << shift_c, (y0 - 1) << shift_c)) {
            top_left = plane[(y0 - 1) * stride + (x0 - 1)];
            av_tl = 1; any_avail = 1;
        } else { av_tl = 0; top_left = (uint16_t)(1 << (bd - 1)); }

        for (int x = 0; x < 2 * n; x += step_g) {
            int xY = (x0 + x) << shift_c;
            int yY = (y0 - 1) << shift_c;
            if (intra_ref_avail(dec, c_idx, xY, yY)) {
                any_avail = 1;
                const uint16_t *tp = plane + (y0 - 1) * stride + (x0 + x);
                for (int dx = 0; dx < step_g; dx++) {
                    top[x + dx] = tp[dx];
                    av_t[x + dx] = 1;
                }
            } else {
                for (int dx = 0; dx < step_g; dx++) av_t[x + dx] = 0;
            }
        }

        /* §8.4.4.2.2 Reference sample substitution */
        if (!any_avail) {
            uint16_t dc = (uint16_t)(1 << (bd - 1));
            top_left = dc;
            for (int i = 0; i < 2 * n; i++) { left[i] = dc; top[i] = dc; }
        } else {
            uint16_t first_val = (uint16_t)(1 << (bd - 1));
            int found = 0;
            for (int y = 2 * n - 1; y >= 0 && !found; y--) {
                if (av_l[y]) { first_val = left[y]; found = 1; }
            }
            if (!found && av_tl) { first_val = top_left; found = 1; }
            for (int x = 0; x < 2 * n && !found; x++) {
                if (av_t[x]) { first_val = top[x]; found = 1; }
            }
            uint16_t cur = first_val;
            for (int y = 2 * n - 1; y >= 0; y--) {
                if (av_l[y]) cur = left[y]; else left[y] = cur;
            }
            if (av_tl) cur = top_left; else top_left = cur;
            for (int x = 0; x < 2 * n; x++) {
                if (av_t[x]) cur = top[x]; else top[x] = cur;
            }
        }
    }

    /* §8.4.4.2.3 Reference sample filtering (LUMA ONLY!) */
    if (c_idx == 0 && mode != 1 && n > 4) {
        int dist_vh = iabs(mode - 26);
        int d10     = iabs(mode - 10);
        if (d10 < dist_vh) dist_vh = d10;
        int thres = (n == 8) ? 7 : ((n == 16) ? 1 : 0);
        if (dist_vh > thres) {
            int strong = 0;
            if (sps->strong_intra_smoothing_enabled && n == 32) {
                int th = 1 << (bd - 5);
                if (iabs((int)top_left + (int)top[63] - 2 * (int)top[31]) < th &&
                    iabs((int)top_left + (int)left[63] - 2 * (int)left[31]) < th) {
                    strong = 1;
                }
            }
            if (strong) {
                int tl = top_left, tr = top[63], bl = left[63];
                for (int i = 0; i < 63; i++) {
                    left[i] = (uint16_t)(((63 - i) * tl + (i + 1) * bl + 32) >> 6);
                    top[i]  = (uint16_t)(((63 - i) * tl + (i + 1) * tr + 32) >> 6);
                }
            } else {
                uint16_t fl[64], ft[64], ftl;
                ftl = (uint16_t)((left[0] + 2 * top_left + top[0] + 2) >> 2);
                fl[0] = (uint16_t)((top_left + 2 * left[0] + left[1] + 2) >> 2);
                ft[0] = (uint16_t)((top_left + 2 * top[0]  + top[1]  + 2) >> 2);
                for (int i = 1; i < 2 * n - 1; i++) {
                    fl[i] = (uint16_t)((left[i - 1] + 2 * left[i] + left[i + 1] + 2) >> 2);
                    ft[i] = (uint16_t)((top[i - 1]  + 2 * top[i]  + top[i + 1]  + 2) >> 2);
                }
                fl[2 * n - 1] = left[2 * n - 1];
                ft[2 * n - 1] = top[2 * n - 1];
                top_left = ftl;
                for (int i = 0; i < 2 * n; i++) { left[i] = fl[i]; top[i] = ft[i]; }
            }
        }
    }

    /* §8.4.4.2.4 Planar (mode 0) */
    if (mode == 0) {
#ifndef HEVC_HOST_TEST
        mvex_hevc_intra_planar(dst, (size_t)stride * 2U, top, left, (uint32_t)log2_sz);
#else
        int tr = (int)top[n];
        int bl = (int)left[n];
        int sh = log2_sz + 1;
        for (int y = 0; y < n; y++) {
            int ly = (int)left[y];
            for (int x = 0; x < n; x++) {
                int v = (n - 1 - x) * ly + (x + 1) * tr +
                        (n - 1 - y) * (int)top[x] + (y + 1) * bl + n;
                dst[y * stride + x] = (uint16_t)(v >> sh);
            }
        }
#endif
        return;
    }

    /* §8.4.4.2.5 DC (mode 1) */
    if (mode == 1) {
        int sum = n;
        for (int i = 0; i < n; i++) sum += (int)top[i] + (int)left[i];
        int dc = sum >> (log2_sz + 1);
#ifndef HEVC_HOST_TEST
        mvex_hevc_intra_dc(dst, (size_t)stride * 2U, (uint32_t)dc, (uint32_t)n);
#else
        for (int y = 0; y < n; y++) {
            for (int x = 0; x < n; x++) dst[y * stride + x] = (uint16_t)dc;
        }
#endif
        if (c_idx == 0 && n < 32) {
            dst[0] = (uint16_t)((left[0] + 2 * dc + top[0] + 2) >> 2);
            for (int x = 1; x < n; x++) dst[x] = (uint16_t)((top[x] + 3 * dc + 2) >> 2);
            for (int y = 1; y < n; y++) dst[y * stride] = (uint16_t)((left[y] + 3 * dc + 2) >> 2);
        }
        return;
    }

    /* §8.4.4.2.6 Angular (modes 2..34) */
    int angle = hevc_intra_pred_angle[mode];
    int inv_a = hevc_intra_inv_angle[mode];
    uint16_t ref_arr[256] __attribute__((aligned(64))); /* centered at offset 64: safe +/-128B ZMM halo */
    uint16_t *ref = ref_arr + 64;

    if (mode >= 18) {
        /* Vertical-ish: main ref = top_left, top[0..n-1] */
        ref[0] = top_left;
        for (int x = 0; x < n; x++) ref[x + 1] = top[x];
        if (angle < 0) {
            int ext = (n * angle) >> 5;
            if (ext < -1) {
                for (int x = -1; x >= ext; x--) {
                    int idx = ((x * inv_a + 128) >> 8) - 1;
                    ref[x] = (idx < 0) ? top_left : left[idx];
                }
            }
        } else {
            for (int x = n; x < 2 * n; x++) ref[x + 1] = top[x];
        }

#ifndef HEVC_HOST_TEST
        mvex_hevc_intra_ang_v(dst, (size_t)stride * 2U, ref, (uint32_t)n, (int32_t)angle);
#else
        for (int y = 0; y < n; y++) {
            int i_idx  = ((y + 1) * angle) >> 5;
            int i_fact = ((y + 1) * angle) & 31;
            if (i_fact != 0) {
                for (int x = 0; x < n; x++) {
                    int v = ((32 - i_fact) * (int)ref[x + i_idx + 1] +
                             i_fact * (int)ref[x + i_idx + 2] + 16) >> 5;
                    dst[y * stride + x] = (uint16_t)v;
                }
            } else {
                for (int x = 0; x < n; x++) {
                    dst[y * stride + x] = ref[x + i_idx + 1];
                }
            }
        }
#endif
        if (mode == 26 && c_idx == 0 && n < 32) {
            for (int y = 0; y < n; y++) {
                dst[y * stride] = (uint16_t)clip3(0, max_pel, (int)top[0] + (((int)left[y] - (int)top_left) >> 1));
            }
        }
    } else {
        /* Horizontal-ish: main ref = top_left, left[0..n-1] */
        ref[0] = top_left;
        for (int y = 0; y < n; y++) ref[y + 1] = left[y];
        if (angle < 0) {
            int ext = (n * angle) >> 5;
            if (ext < -1) {
                for (int y = -1; y >= ext; y--) {
                    int idx = ((y * inv_a + 128) >> 8) - 1;
                    ref[y] = (idx < 0) ? top_left : top[idx];
                }
            }
        } else {
            for (int y = n; y < 2 * n; y++) ref[y + 1] = left[y];
        }

#ifndef HEVC_HOST_TEST
        mvex_hevc_intra_ang_h(dst, (size_t)stride * 2U, ref, (uint32_t)n, (int32_t)angle);
#else
        for (int x = 0; x < n; x++) {
            int i_idx  = ((x + 1) * angle) >> 5;
            int i_fact = ((x + 1) * angle) & 31;
            if (i_fact != 0) {
                for (int y = 0; y < n; y++) {
                    int v = ((32 - i_fact) * (int)ref[y + i_idx + 1] +
                             i_fact * (int)ref[y + i_idx + 2] + 16) >> 5;
                    dst[y * stride + x] = (uint16_t)v;
                }
            } else {
                for (int y = 0; y < n; y++) {
                    dst[y * stride + x] = ref[y + i_idx + 1];
                }
            }
        }
#endif
        if (mode == 10 && c_idx == 0 && n < 32) {
            for (int x = 0; x < n; x++) {
                dst[x] = (uint16_t)clip3(0, max_pel, (int)left[0] + (((int)top[x] - (int)top_left) >> 1));
            }
        }
    }
}

void hevc_intra_pred_luma(struct hevc_dec *dec, int x0, int y0, int log2_sz, int mode) {
    intra_pred_core(dec, 0, x0, y0, log2_sz, mode);
}

void hevc_intra_pred_chroma(struct hevc_dec *dec, int c_idx, int x0, int y0, int log2_sz, int mode) {
    intra_pred_core(dec, c_idx, x0, y0, log2_sz, mode);
}

/* =========================================================================
 * §8.5.3.3 INTER PREDICTION (8-tap Luma Qpel & 4-tap Chroma Epel)
 * ========================================================================= */
static void mc_luma_pred(const uint16_t *ref, int rstride, int pic_w, int pic_h,
                         int x0, int y0, int w, int h, int mvx, int mvy,
                         int bd, int16_t *out_tmp, int out_stride, int16_t *scratch) {
    int ix = x0 + (mvx >> 2);
    int iy = y0 + (mvy >> 2);
    int fx = mvx & 3;
    int fy = mvy & 3;
    int shift1 = bd - 8;
    int shift3 = 14 - bd;

    /* Fast path: interior block with no clamping needed */
    int safe = (ix - 3 >= 0 && ix + w + 4 <= pic_w && iy - 3 >= 0 && iy + h + 4 <= pic_h);

    if (fx == 0 && fy == 0) {
        if (safe) {
            const uint16_t *sp = ref + iy * rstride + ix;
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) out_tmp[y * out_stride + x] = (int16_t)(sp[x] << shift3);
                sp += rstride;
            }
        } else {
            for (int y = 0; y < h; y++) {
                int cy = clip3(0, pic_h - 1, iy + y);
                const uint16_t *sp = ref + cy * rstride;
                for (int x = 0; x < w; x++) {
                    int cx = clip3(0, pic_w - 1, ix + x);
                    out_tmp[y * out_stride + x] = (int16_t)(sp[cx] << shift3);
                }
            }
        }
    } else if (fy == 0) {
        const int8_t *f = hevc_qpel_filter[fx];
        for (int y = 0; y < h; y++) {
            int cy = clip3(0, pic_h - 1, iy + y);
            const uint16_t *sp = ref + cy * rstride;
            if (safe) {
                for (int x = 0; x < w; x++) {
                    const uint16_t *p = sp + ix + x - 3;
                    int sum = p[0]*f[0] + p[1]*f[1] + p[2]*f[2] + p[3]*f[3] +
                              p[4]*f[4] + p[5]*f[5] + p[6]*f[6] + p[7]*f[7];
                    out_tmp[y * out_stride + x] = (int16_t)(sum >> shift1);
                }
            } else {
                for (int x = 0; x < w; x++) {
                    int sum = 0;
                    for (int t = 0; t < 8; t++) {
                        int cx = clip3(0, pic_w - 1, ix + x + t - 3);
                        sum += (int)sp[cx] * (int)f[t];
                    }
                    out_tmp[y * out_stride + x] = (int16_t)(sum >> shift1);
                }
            }
        }
    } else if (fx == 0) {
        const int8_t *f = hevc_qpel_filter[fy];
        for (int y = 0; y < h; y++) {
            if (safe) {
                const uint16_t *sp = ref + (iy + y - 3) * rstride + ix;
                for (int x = 0; x < w; x++) {
                    int sum = sp[x]*f[0] + sp[rstride+x]*f[1] + sp[2*rstride+x]*f[2] + sp[3*rstride+x]*f[3] +
                              sp[4*rstride+x]*f[4] + sp[5*rstride+x]*f[5] + sp[6*rstride+x]*f[6] + sp[7*rstride+x]*f[7];
                    out_tmp[y * out_stride + x] = (int16_t)(sum >> shift1);
                }
            } else {
                for (int x = 0; x < w; x++) {
                    int cx = clip3(0, pic_w - 1, ix + x);
                    int sum = 0;
                    for (int t = 0; t < 8; t++) {
                        int cy = clip3(0, pic_h - 1, iy + y + t - 3);
                        sum += (int)ref[cy * rstride + cx] * (int)f[t];
                    }
                    out_tmp[y * out_stride + x] = (int16_t)(sum >> shift1);
                }
            }
        }
    } else {
        const int8_t *fh = hevc_qpel_filter[fx];
        const int8_t *fv = hevc_qpel_filter[fy];
        int th = h + 7;
        for (int y = 0; y < th; y++) {
            int cy = clip3(0, pic_h - 1, iy + y - 3);
            const uint16_t *sp = ref + cy * rstride;
            if (safe) {
                for (int x = 0; x < w; x++) {
                    const uint16_t *p = sp + ix + x - 3;
                    int sum = p[0]*fh[0] + p[1]*fh[1] + p[2]*fh[2] + p[3]*fh[3] +
                              p[4]*fh[4] + p[5]*fh[5] + p[6]*fh[6] + p[7]*fh[7];
                    scratch[y * 64 + x] = (int16_t)(sum >> shift1);
                }
            } else {
                for (int x = 0; x < w; x++) {
                    int sum = 0;
                    for (int t = 0; t < 8; t++) {
                        int cx = clip3(0, pic_w - 1, ix + x + t - 3);
                        sum += (int)sp[cx] * (int)fh[t];
                    }
                    scratch[y * 64 + x] = (int16_t)(sum >> shift1);
                }
            }
        }
        for (int y = 0; y < h; y++) {
            const int16_t *s = scratch + y * 64;
            for (int x = 0; x < w; x++) {
                int sum = s[x]*fv[0] + s[64+x]*fv[1] + s[128+x]*fv[2] + s[192+x]*fv[3] +
                          s[256+x]*fv[4] + s[320+x]*fv[5] + s[384+x]*fv[6] + s[448+x]*fv[7];
                out_tmp[y * out_stride + x] = (int16_t)(sum >> 6);
            }
        }
    }
}

static void mc_chroma_pred(const uint16_t *ref, int rstride, int pic_w, int pic_h,
                           int x0, int y0, int w, int h, int mvx, int mvy,
                           int bd, int16_t *out_tmp, int out_stride, int16_t *scratch) {
    int ix = x0 + (mvx >> 3);
    int iy = y0 + (mvy >> 3);
    int fx = mvx & 7;
    int fy = mvy & 7;
    int shift1 = bd - 8;
    int shift3 = 14 - bd;
    int safe = (ix - 1 >= 0 && ix + w + 2 <= pic_w && iy - 1 >= 0 && iy + h + 2 <= pic_h);

    if (fx == 0 && fy == 0) {
        if (safe) {
            const uint16_t *sp = ref + iy * rstride + ix;
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) out_tmp[y * out_stride + x] = (int16_t)(sp[x] << shift3);
                sp += rstride;
            }
        } else {
            for (int y = 0; y < h; y++) {
                int cy = clip3(0, pic_h - 1, iy + y);
                const uint16_t *sp = ref + cy * rstride;
                for (int x = 0; x < w; x++) {
                    int cx = clip3(0, pic_w - 1, ix + x);
                    out_tmp[y * out_stride + x] = (int16_t)(sp[cx] << shift3);
                }
            }
        }
    } else if (fy == 0) {
        const int8_t *f = hevc_epel_filter[fx];
        for (int y = 0; y < h; y++) {
            int cy = clip3(0, pic_h - 1, iy + y);
            const uint16_t *sp = ref + cy * rstride;
            if (safe) {
                for (int x = 0; x < w; x++) {
                    const uint16_t *p = sp + ix + x - 1;
                    int sum = p[0]*f[0] + p[1]*f[1] + p[2]*f[2] + p[3]*f[3];
                    out_tmp[y * out_stride + x] = (int16_t)(sum >> shift1);
                }
            } else {
                for (int x = 0; x < w; x++) {
                    int sum = 0;
                    for (int t = 0; t < 4; t++) {
                        int cx = clip3(0, pic_w - 1, ix + x + t - 1);
                        sum += (int)sp[cx] * (int)f[t];
                    }
                    out_tmp[y * out_stride + x] = (int16_t)(sum >> shift1);
                }
            }
        }
    } else if (fx == 0) {
        const int8_t *f = hevc_epel_filter[fy];
        for (int y = 0; y < h; y++) {
            if (safe) {
                const uint16_t *sp = ref + (iy + y - 1) * rstride + ix;
                for (int x = 0; x < w; x++) {
                    int sum = sp[x]*f[0] + sp[rstride+x]*f[1] + sp[2*rstride+x]*f[2] + sp[3*rstride+x]*f[3];
                    out_tmp[y * out_stride + x] = (int16_t)(sum >> shift1);
                }
            } else {
                for (int x = 0; x < w; x++) {
                    int cx = clip3(0, pic_w - 1, ix + x);
                    int sum = 0;
                    for (int t = 0; t < 4; t++) {
                        int cy = clip3(0, pic_h - 1, iy + y + t - 1);
                        sum += (int)ref[cy * rstride + cx] * (int)f[t];
                    }
                    out_tmp[y * out_stride + x] = (int16_t)(sum >> shift1);
                }
            }
        }
    } else {
        const int8_t *fh = hevc_epel_filter[fx];
        const int8_t *fv = hevc_epel_filter[fy];
        int th = h + 3;
        for (int y = 0; y < th; y++) {
            int cy = clip3(0, pic_h - 1, iy + y - 1);
            const uint16_t *sp = ref + cy * rstride;
            if (safe) {
                for (int x = 0; x < w; x++) {
                    const uint16_t *p = sp + ix + x - 1;
                    int sum = p[0]*fh[0] + p[1]*fh[1] + p[2]*fh[2] + p[3]*fh[3];
                    scratch[y * 64 + x] = (int16_t)(sum >> shift1);
                }
            } else {
                for (int x = 0; x < w; x++) {
                    int sum = 0;
                    for (int t = 0; t < 4; t++) {
                        int cx = clip3(0, pic_w - 1, ix + x + t - 1);
                        sum += (int)sp[cx] * (int)fh[t];
                    }
                    scratch[y * 64 + x] = (int16_t)(sum >> shift1);
                }
            }
        }
        for (int y = 0; y < h; y++) {
            const int16_t *s = scratch + y * 64;
            for (int x = 0; x < w; x++) {
                int sum = s[x]*fv[0] + s[64+x]*fv[1] + s[128+x]*fv[2] + s[192+x]*fv[3];
                out_tmp[y * out_stride + x] = (int16_t)(sum >> 6);
            }
        }
    }
}

#ifndef HEVC_HOST_TEST
static const int32_t hevc_qpel_i32[4][8] __attribute__((aligned(64))) = {
    {  0,  0,   0, 64,  0,   0,  0,  0 },
    { -1,  4, -10, 58, 17,  -5,  1,  0 },
    { -1,  4, -11, 40, 40, -11,  4, -1 },
    {  0,  1,  -5, 17, 58, -10,  4, -1 }
};
static const int32_t hevc_epel_i32[8][4] __attribute__((aligned(64))) = {
    {  0, 64,  0,  0 },
    { -2, 58, 10, -2 },
    { -4, 54, 16, -2 },
    { -6, 46, 28, -4 },
    { -4, 36, 36, -4 },
    { -4, 28, 46, -6 },
    { -2, 16, 54, -4 },
    { -2, 10, 58, -2 }
};

/* Direct fused 512-bit MVEX uni-prediction path (zero tmp0/scratch RAM bounce, 16px border-padded DPB!) */
static int mvex_mc_luma_uni_fast(uint16_t *dst, int dstride,
                                 const uint16_t *ref, int rstride, int pic_w, int pic_h,
                                 int x0, int y0, int w, int h, int mvx, int mvy, int bd) {
    int ix = x0 + (mvx >> 2);
    int iy = y0 + (mvy >> 2);
    int fx = mvx & 3;
    int fy = mvy & 3;
    if (ix - 3 < -16 || ix + w + 4 > pic_w + 16 || iy - 3 < -16 || iy + h + 4 > pic_h + 16) return 0;
    uint32_t max_p = (uint32_t)((1 << bd) - 1);
    size_t ds_b = (size_t)dstride * 2U;
    size_t ss_b = (size_t)rstride * 2U;
    if (fx == 0 && fy == 0) {
        mvex_hevc_mc_copy(dst, ds_b, ref + iy * rstride + ix, ss_b, (uint32_t)w, (uint32_t)h);
    } else if (fy == 0) {
        mvex_hevc_qpel_h_uni(dst, ds_b, ref + iy * rstride + ix - 3, ss_b,
                             (uint32_t)w, (uint32_t)h, hevc_qpel_i32[fx], max_p);
    } else if (fx == 0) {
        mvex_hevc_qpel_v_uni(dst, ds_b, ref + (iy - 3) * rstride + ix, ss_b,
                             (uint32_t)w, (uint32_t)h, hevc_qpel_i32[fy], max_p);
    } else {
        mvex_hevc_qpel_hv_uni(dst, ds_b, ref + (iy - 3) * rstride + ix - 3, ss_b,
                              (uint32_t)w, (uint32_t)h, hevc_qpel_i32[fx], hevc_qpel_i32[fy], (uint32_t)bd);
    }
    return 1;
}

static int mvex_mc_chroma_uni_fast(uint16_t *dst, int dstride,
                                   const uint16_t *ref, int rstride, int pic_w, int pic_h,
                                   int x0, int y0, int w, int h, int mvx, int mvy, int bd) {
    int ix = x0 + (mvx >> 3);
    int iy = y0 + (mvy >> 3);
    int fx = mvx & 7;
    int fy = mvy & 7;
    if (ix - 1 < -8 || ix + w + 2 > pic_w + 8 || iy - 1 < -8 || iy + h + 2 > pic_h + 8) return 0;
    uint32_t max_p = (uint32_t)((1 << bd) - 1);
    size_t ds_b = (size_t)dstride * 2U;
    size_t ss_b = (size_t)rstride * 2U;
    if (fx == 0 && fy == 0) {
        mvex_hevc_mc_copy(dst, ds_b, ref + iy * rstride + ix, ss_b, (uint32_t)w, (uint32_t)h);
    } else if (fy == 0) {
        mvex_hevc_epel_h_uni(dst, ds_b, ref + iy * rstride + ix - 1, ss_b,
                             (uint32_t)w, (uint32_t)h, hevc_epel_i32[fx], max_p);
    } else if (fx == 0) {
        mvex_hevc_epel_v_uni(dst, ds_b, ref + (iy - 1) * rstride + ix, ss_b,
                             (uint32_t)w, (uint32_t)h, hevc_epel_i32[fy], max_p);
    } else {
        mvex_hevc_epel_hv_uni(dst, ds_b, ref + (iy - 1) * rstride + ix - 1, ss_b,
                              (uint32_t)w, (uint32_t)h, hevc_epel_i32[fx], hevc_epel_i32[fy], (uint32_t)bd);
    }
    return 1;
}
#endif

static __attribute__((noinline)) void hevc_inter_pred_luma_slow(
    struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
    const struct hevc_mvf *mvf, const struct hevc_pic *rpic0, const struct hevc_pic *rpic1) {
    const struct hevc_sps *sps = &dec->sps;
    int bd_y = sps->bit_depth_y, max_y = (1 << bd_y) - 1;
    int sh3_y = 14 - bd_y, off3_y = 1 << (sh3_y - 1);
    int16_t tmp0[64 * 64], tmp1[64 * 64];
    uint16_t *dy = dec->cur_pic->y + yPb * dec->cur_pic->stride_y + xPb;
    int sy = dec->cur_pic->stride_y;
    if (rpic0 && !rpic1) {
        mc_luma_pred(rpic0->y, rpic0->stride_y, sps->width, sps->height,
                     xPb, yPb, nPbW, nPbH, mvf->mv[0].x, mvf->mv[0].y,
                     bd_y, tmp0, 64, dec->tmp_mc);
        for (int y = 0; y < nPbH; y++)
            for (int x = 0; x < nPbW; x++)
                dy[y * sy + x] = (uint16_t)clip3(0, max_y, ((int)tmp0[y * 64 + x] + off3_y) >> sh3_y);
    } else if (!rpic0 && rpic1) {
        mc_luma_pred(rpic1->y, rpic1->stride_y, sps->width, sps->height,
                     xPb, yPb, nPbW, nPbH, mvf->mv[1].x, mvf->mv[1].y,
                     bd_y, tmp1, 64, dec->tmp_mc);
        for (int y = 0; y < nPbH; y++)
            for (int x = 0; x < nPbW; x++)
                dy[y * sy + x] = (uint16_t)clip3(0, max_y, ((int)tmp1[y * 64 + x] + off3_y) >> sh3_y);
    } else {
        mc_luma_pred(rpic0->y, rpic0->stride_y, sps->width, sps->height,
                     xPb, yPb, nPbW, nPbH, mvf->mv[0].x, mvf->mv[0].y,
                     bd_y, tmp0, 64, dec->tmp_mc);
        mc_luma_pred(rpic1->y, rpic1->stride_y, sps->width, sps->height,
                     xPb, yPb, nPbW, nPbH, mvf->mv[1].x, mvf->mv[1].y,
                     bd_y, tmp1, 64, dec->tmp_mc);
        int off_bi = 1 << sh3_y;
        for (int y = 0; y < nPbH; y++)
            for (int x = 0; x < nPbW; x++)
                dy[y * sy + x] = (uint16_t)clip3(0, max_y, ((int)tmp0[y * 64 + x] + (int)tmp1[y * 64 + x] + off_bi) >> (sh3_y + 1));
    }
}

static __attribute__((noinline)) void hevc_inter_pred_chroma_slow(
    struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
    const struct hevc_mvf *mvf, const struct hevc_pic *rpic0, const struct hevc_pic *rpic1) {
    const struct hevc_sps *sps = &dec->sps;
    int bd_c = sps->bit_depth_c, max_c = (1 << bd_c) - 1;
    int sh3_c = 14 - bd_c, off3_c = 1 << (sh3_c - 1);
    int16_t tmp0[64 * 64], tmp1[64 * 64];
    int xc = xPb >> 1, yc = yPb >> 1, wc = nPbW >> 1, hc = nPbH >> 1;
    int cw = sps->width >> 1, ch = sps->height >> 1;
    int sc = dec->cur_pic->stride_c;
    uint16_t *du = dec->cur_pic->u + yc * sc + xc;
    uint16_t *dv = dec->cur_pic->v + yc * sc + xc;
    if (rpic0 && !rpic1) {
        mc_chroma_pred(rpic0->u, rpic0->stride_c, cw, ch, xc, yc, wc, hc,
                       mvf->mv[0].x, mvf->mv[0].y, bd_c, tmp0, 64, dec->tmp_mc_c);
        for (int y = 0; y < hc; y++)
            for (int x = 0; x < wc; x++)
                du[y * sc + x] = (uint16_t)clip3(0, max_c, ((int)tmp0[y * 64 + x] + off3_c) >> sh3_c);
        mc_chroma_pred(rpic0->v, rpic0->stride_c, cw, ch, xc, yc, wc, hc,
                       mvf->mv[0].x, mvf->mv[0].y, bd_c, tmp0, 64, dec->tmp_mc_c);
        for (int y = 0; y < hc; y++)
            for (int x = 0; x < wc; x++)
                dv[y * sc + x] = (uint16_t)clip3(0, max_c, ((int)tmp0[y * 64 + x] + off3_c) >> sh3_c);
    } else if (!rpic0 && rpic1) {
        mc_chroma_pred(rpic1->u, rpic1->stride_c, cw, ch, xc, yc, wc, hc,
                       mvf->mv[1].x, mvf->mv[1].y, bd_c, tmp1, 64, dec->tmp_mc_c);
        for (int y = 0; y < hc; y++)
            for (int x = 0; x < wc; x++)
                du[y * sc + x] = (uint16_t)clip3(0, max_c, ((int)tmp1[y * 64 + x] + off3_c) >> sh3_c);
        mc_chroma_pred(rpic1->v, rpic1->stride_c, cw, ch, xc, yc, wc, hc,
                       mvf->mv[1].x, mvf->mv[1].y, bd_c, tmp1, 64, dec->tmp_mc_c);
        for (int y = 0; y < hc; y++)
            for (int x = 0; x < wc; x++)
                dv[y * sc + x] = (uint16_t)clip3(0, max_c, ((int)tmp1[y * 64 + x] + off3_c) >> sh3_c);
    } else {
        int off_bi = 1 << sh3_c;
        mc_chroma_pred(rpic0->u, rpic0->stride_c, cw, ch, xc, yc, wc, hc,
                       mvf->mv[0].x, mvf->mv[0].y, bd_c, tmp0, 64, dec->tmp_mc_c);
        mc_chroma_pred(rpic1->u, rpic1->stride_c, cw, ch, xc, yc, wc, hc,
                       mvf->mv[1].x, mvf->mv[1].y, bd_c, tmp1, 64, dec->tmp_mc_c);
        for (int y = 0; y < hc; y++)
            for (int x = 0; x < wc; x++)
                du[y * sc + x] = (uint16_t)clip3(0, max_c, ((int)tmp0[y * 64 + x] + (int)tmp1[y * 64 + x] + off_bi) >> (sh3_c + 1));
        mc_chroma_pred(rpic0->v, rpic0->stride_c, cw, ch, xc, yc, wc, hc,
                       mvf->mv[0].x, mvf->mv[0].y, bd_c, tmp0, 64, dec->tmp_mc_c);
        mc_chroma_pred(rpic1->v, rpic1->stride_c, cw, ch, xc, yc, wc, hc,
                       mvf->mv[1].x, mvf->mv[1].y, bd_c, tmp1, 64, dec->tmp_mc_c);
        for (int y = 0; y < hc; y++)
            for (int x = 0; x < wc; x++)
                dv[y * sc + x] = (uint16_t)clip3(0, max_c, ((int)tmp0[y * 64 + x] + (int)tmp1[y * 64 + x] + off_bi) >> (sh3_c + 1));
    }
}

void hevc_inter_pred_luma(struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
                          const struct hevc_mvf *mvf) {
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_slice_hdr *sh = &dec->sh;
    (void)sps;
    int p0 = (mvf->pred_flag & 1U) ? 1 : 0;
    int p1 = (mvf->pred_flag & 2U) ? 1 : 0;
    const struct hevc_pic *rpic0 = (p0 && mvf->ref_idx[0] >= 0 && sh->ref_l0[mvf->ref_idx[0]] >= 0)
                                       ? &dec->dpb[sh->ref_l0[mvf->ref_idx[0]]] : (const struct hevc_pic *)0;
    const struct hevc_pic *rpic1 = (p1 && mvf->ref_idx[1] >= 0 && sh->ref_l1[mvf->ref_idx[1]] >= 0)
                                       ? &dec->dpb[sh->ref_l1[mvf->ref_idx[1]]] : (const struct hevc_pic *)0;
    if (!rpic0 && !rpic1) return;
#ifndef HEVC_HOST_TEST
    if (rpic0 && !rpic1) {
        int sy = dec->cur_pic->stride_y;
        if (mvex_mc_luma_uni_fast(dec->cur_pic->y + yPb * sy + xPb, sy,
                                  rpic0->y, rpic0->stride_y, sps->width, sps->height,
                                  xPb, yPb, nPbW, nPbH, mvf->mv[0].x, mvf->mv[0].y, sps->bit_depth_y)) {
            return;
        }
    }
#endif
    hevc_inter_pred_luma_slow(dec, xPb, yPb, nPbW, nPbH, mvf, rpic0, rpic1);
}

void hevc_inter_pred_chroma(struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
                            const struct hevc_mvf *mvf) {
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_slice_hdr *sh = &dec->sh;
    (void)sps;
    int p0 = (mvf->pred_flag & 1U) ? 1 : 0;
    int p1 = (mvf->pred_flag & 2U) ? 1 : 0;
    const struct hevc_pic *rpic0 = (p0 && mvf->ref_idx[0] >= 0 && sh->ref_l0[mvf->ref_idx[0]] >= 0)
                                       ? &dec->dpb[sh->ref_l0[mvf->ref_idx[0]]] : (const struct hevc_pic *)0;
    const struct hevc_pic *rpic1 = (p1 && mvf->ref_idx[1] >= 0 && sh->ref_l1[mvf->ref_idx[1]] >= 0)
                                       ? &dec->dpb[sh->ref_l1[mvf->ref_idx[1]]] : (const struct hevc_pic *)0;
    if (!rpic0 && !rpic1) return;
#ifndef HEVC_HOST_TEST
    if (rpic0 && !rpic1) {
        int sc = dec->cur_pic->stride_c;
        int xc = xPb >> 1, yc = yPb >> 1, wc = nPbW >> 1, hc = nPbH >> 1;
        int cw = sps->width >> 1, ch = sps->height >> 1;
        int cu_ok = mvex_mc_chroma_uni_fast(dec->cur_pic->u + yc * sc + xc, sc,
                                            rpic0->u, rpic0->stride_c, cw, ch,
                                            xc, yc, wc, hc, mvf->mv[0].x, mvf->mv[0].y, sps->bit_depth_c);
        int cv_ok = mvex_mc_chroma_uni_fast(dec->cur_pic->v + yc * sc + xc, sc,
                                            rpic0->v, rpic0->stride_c, cw, ch,
                                            xc, yc, wc, hc, mvf->mv[0].x, mvf->mv[0].y, sps->bit_depth_c);
        if (cu_ok && cv_ok) return;
    }
#endif
    hevc_inter_pred_chroma_slow(dec, xPb, yPb, nPbW, nPbH, mvf, rpic0, rpic1);
}

void hevc_inter_pred_pu(struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
                        const struct hevc_mvf *mvf) {
    hevc_inter_pred_luma(dec, xPb, yPb, nPbW, nPbH, mvf);
    hevc_inter_pred_chroma(dec, xPb, yPb, nPbW, nPbH, mvf);
}

/* =========================================================================
 * §8.6.2-§8.6.4 INVERSE TRANSFORM (DST4, DCT4/8/16/32, Transform Skip) + ADD
 * ========================================================================= */
void hevc_idct_add(uint16_t *dst, int stride, int16_t *coeffs, int log2_sz,
                   int is_intra_luma_4x4, int transform_skip, int bd) {
    int n = 1 << log2_sz;
    int max_pel = (1 << bd) - 1;
    int bd_shift = 20 - bd;
    int bd_rnd   = 1 << (bd_shift - 1);

    if (transform_skip) {
        /* §8.6.2 Eq. (8-266, 8-268, 8-269): r = ((d << (5 + log2_sz)) + (1 << (bd_shift - 1))) >> bd_shift */
        int ts_shift = 5 + log2_sz;
        for (int y = 0; y < n; y++) {
            for (int x = 0; x < n; x++) {
                int r = (((int)coeffs[y * n + x] << ts_shift) + bd_rnd) >> bd_shift;
                dst[y * stride + x] = (uint16_t)clip3(0, max_pel, (int)dst[y * stride + x] + r);
            }
        }
        return;
    }

#ifndef HEVC_HOST_TEST
    size_t ds_b = (size_t)stride * 2U;
    if (log2_sz == 2) {
        if (is_intra_luma_4x4) mvex_hevc_idst4_add(dst, ds_b, coeffs, (uint32_t)bd);
        else                   mvex_hevc_idct4_add(dst, ds_b, coeffs, (uint32_t)bd);
        return;
    } else if (log2_sz == 3) {
        mvex_hevc_idct8_add(dst, ds_b, coeffs, (uint32_t)bd);
        return;
    } else if (log2_sz == 4) {
        mvex_hevc_idct16_add(dst, ds_b, coeffs, (uint32_t)bd);
        return;
    } else if (log2_sz == 5) {
        mvex_hevc_idct32_add(dst, ds_b, coeffs, (uint32_t)bd);
        return;
    }
#endif

    int16_t tmp[1024]; /* g[y * n + x] after vertical 1D pass */

    if (is_intra_luma_4x4 && n == 4) {
        /* 4x4 DST: vertical pass on columns */
        for (int x = 0; x < 4; x++) {
            int c0 = coeffs[0 * 4 + x], c1 = coeffs[1 * 4 + x];
            int c2 = coeffs[2 * 4 + x], c3 = coeffs[3 * 4 + x];
            for (int i = 0; i < 4; i++) {
                int e = hevc_dst4[0][i] * c0 + hevc_dst4[1][i] * c1 +
                        hevc_dst4[2][i] * c2 + hevc_dst4[3][i] * c3;
                tmp[i * 4 + x] = (int16_t)clip3(-32768, 32767, (e + 64) >> 7);
            }
        }
        /* Horizontal pass on rows + add */
        for (int y = 0; y < 4; y++) {
            int g0 = tmp[y * 4 + 0], g1 = tmp[y * 4 + 1];
            int g2 = tmp[y * 4 + 2], g3 = tmp[y * 4 + 3];
            for (int i = 0; i < 4; i++) {
                int r_raw = hevc_dst4[0][i] * g0 + hevc_dst4[1][i] * g1 +
                            hevc_dst4[2][i] * g2 + hevc_dst4[3][i] * g3;
                int r = (r_raw + bd_rnd) >> bd_shift;
                dst[y * stride + i] = (uint16_t)clip3(0, max_pel, (int)dst[y * stride + i] + r);
            }
        }
        return;
    }

    /* General N x N DCT (N = 4, 8, 16, 32) using exact even/odd butterfly symmetry! */
    int step = 32 >> log2_sz;
    int half = n >> 1;

    /* Pass 1: Vertical 1D IDCT on columns -> tmp[y * n + x] */
    for (int x = 0; x < n; x++) {
        int even[16], odd[16];
        for (int i = 0; i < half; i++) { even[i] = 0; odd[i] = 0; }
        for (int j = 0; j < n; j += 2) {
            int cj = coeffs[j * n + x];
            if (cj) {
                const int8_t *row = hevc_dct32[j * step];
                for (int i = 0; i < half; i++) even[i] += row[i] * cj;
            }
        }
        for (int j = 1; j < n; j += 2) {
            int cj = coeffs[j * n + x];
            if (cj) {
                const int8_t *row = hevc_dct32[j * step];
                for (int i = 0; i < half; i++) odd[i] += row[i] * cj;
            }
        }
        for (int i = 0; i < half; i++) {
            tmp[i * n + x]           = (int16_t)clip3(-32768, 32767, (even[i] + odd[i] + 64) >> 7);
            tmp[(n - 1 - i) * n + x] = (int16_t)clip3(-32768, 32767, (even[i] - odd[i] + 64) >> 7);
        }
    }

    /* Pass 2: Horizontal 1D IDCT on rows + add to dst */
    for (int y = 0; y < n; y++) {
        const int16_t *gr = tmp + y * n;
        int even[16], odd[16];
        for (int i = 0; i < half; i++) { even[i] = 0; odd[i] = 0; }
        for (int j = 0; j < n; j += 2) {
            int gj = gr[j];
            if (gj) {
                const int8_t *row = hevc_dct32[j * step];
                for (int i = 0; i < half; i++) even[i] += row[i] * gj;
            }
        }
        for (int j = 1; j < n; j += 2) {
            int gj = gr[j];
            if (gj) {
                const int8_t *row = hevc_dct32[j * step];
                for (int i = 0; i < half; i++) odd[i] += row[i] * gj;
            }
        }
        uint16_t *dr = dst + y * stride;
        for (int i = 0; i < half; i++) {
            int r0 = (even[i] + odd[i] + bd_rnd) >> bd_shift;
            int r1 = (even[i] - odd[i] + bd_rnd) >> bd_shift;
            dr[i]         = (uint16_t)clip3(0, max_pel, (int)dr[i] + r0);
            dr[n - 1 - i] = (uint16_t)clip3(0, max_pel, (int)dr[n - 1 - i] + r1);
        }
    }
}

/* =========================================================================
 * §8.7.2 IN-LOOP DEBLOCKING FILTER (Vertical Edges, then Horizontal Edges)
 * ========================================================================= */
static inline int compute_bs(const struct hevc_dec *dec, int qx4, int qy4, int px4, int py4, int is_vert) {
    const struct hevc_sps *sps = &dec->sps;
    int pw = sps->min_pu_w;
    (void)pw;
    uint8_t ef = is_vert ? dec->edge_v[qy4 * pw + qx4] : dec->edge_h[qy4 * pw + qx4];
    if (!(ef & 1U)) return 0; /* Not a CU/PU/TU boundary */

    const struct hevc_mvf *mq = &dec->mvf[qy4 * pw + qx4];
    const struct hevc_mvf *mp = &dec->mvf[py4 * pw + px4];
    if (mq->is_intra || mp->is_intra) return 2;

    /* TU boundary with non-zero luma transform coefficient on either side */
    if ((ef & 2U) && (dec->cbf_y[qy4 * pw + qx4] || dec->cbf_y[py4 * pw + px4])) return 1;

    /* PU/CU boundary motion difference check (§8.7.2.4) */
    const struct hevc_slice_hdr *sh = &dec->sh;
    int q_p0 = (mq->pred_flag & 1U) ? sh->ref_poc_l0[mq->ref_idx[0]] : -999999;
    int q_p1 = (mq->pred_flag & 2U) ? sh->ref_poc_l1[mq->ref_idx[1]] : -999999;
    int p_p0 = (mp->pred_flag & 1U) ? sh->ref_poc_l0[mp->ref_idx[0]] : -999999;
    int p_p1 = (mp->pred_flag & 2U) ? sh->ref_poc_l1[mp->ref_idx[1]] : -999999;

    int q_n = ((mq->pred_flag & 1U) ? 1 : 0) + ((mq->pred_flag & 2U) ? 1 : 0);
    int p_n = ((mp->pred_flag & 1U) ? 1 : 0) + ((mp->pred_flag & 2U) ? 1 : 0);
    if (q_n != p_n) return 1;

    if (q_n == 1) {
        int qp = (mq->pred_flag & 1U) ? q_p0 : q_p1;
        int pp = (mp->pred_flag & 1U) ? p_p0 : p_p1;
        struct hevc_mv qm = (mq->pred_flag & 1U) ? mq->mv[0] : mq->mv[1];
        struct hevc_mv pm = (mp->pred_flag & 1U) ? mp->mv[0] : mp->mv[1];
        if (qp != pp || iabs(qm.x - pm.x) >= 4 || iabs(qm.y - pm.y) >= 4) return 1;
        return 0;
    }
    if (q_n == 2) {
        if ((q_p0 == p_p0 && q_p1 == p_p1) || (q_p0 == p_p1 && q_p1 == p_p0)) {
            if (q_p0 == q_p1) {
                int m1 = (iabs(mq->mv[0].x - mp->mv[0].x) >= 4 || iabs(mq->mv[0].y - mp->mv[0].y) >= 4 ||
                          iabs(mq->mv[1].x - mp->mv[1].x) >= 4 || iabs(mq->mv[1].y - mp->mv[1].y) >= 4);
                int m2 = (iabs(mq->mv[0].x - mp->mv[1].x) >= 4 || iabs(mq->mv[0].y - mp->mv[1].y) >= 4 ||
                          iabs(mq->mv[1].x - mp->mv[0].x) >= 4 || iabs(mq->mv[1].y - mp->mv[0].y) >= 4);
                return (m1 && m2) ? 1 : 0;
            } else if (q_p0 == p_p0) {
                if (iabs(mq->mv[0].x - mp->mv[0].x) >= 4 || iabs(mq->mv[0].y - mp->mv[0].y) >= 4 ||
                    iabs(mq->mv[1].x - mp->mv[1].x) >= 4 || iabs(mq->mv[1].y - mp->mv[1].y) >= 4) return 1;
            } else {
                if (iabs(mq->mv[0].x - mp->mv[1].x) >= 4 || iabs(mq->mv[0].y - mp->mv[1].y) >= 4 ||
                    iabs(mq->mv[1].x - mp->mv[0].x) >= 4 || iabs(mq->mv[1].y - mp->mv[0].y) >= 4) return 1;
            }
            return 0;
        }
        return 1;
    }
    return 0;
}

static void dbf_luma_edge4(uint16_t *p_base, int step_pel, int step_line,
                           int beta, int tc, int max_pel) {
    /* Extract line 0 and line 3 samples (p3..p0 | q0..q3) for §8.7.2.5.4 decision */
    int p0_0 = p_base[-1 * step_pel], p1_0 = p_base[-2 * step_pel], p2_0 = p_base[-3 * step_pel], p3_0 = p_base[-4 * step_pel];
    int q0_0 = p_base[ 0 * step_pel], q1_0 = p_base[ 1 * step_pel], q2_0 = p_base[ 2 * step_pel], q3_0 = p_base[ 3 * step_pel];

    uint16_t *l3 = p_base + 3 * step_line;
    int p0_3 = l3[-1 * step_pel], p1_3 = l3[-2 * step_pel], p2_3 = l3[-3 * step_pel], p3_3 = l3[-4 * step_pel];
    int q0_3 = l3[ 0 * step_pel], q1_3 = l3[ 1 * step_pel], q2_3 = l3[ 2 * step_pel], q3_3 = l3[ 3 * step_pel];

    int dp0 = iabs(p2_0 - 2 * p1_0 + p0_0);
    int dp3 = iabs(p2_3 - 2 * p1_3 + p0_3);
    int dq0 = iabs(q2_0 - 2 * q1_0 + q0_0);
    int dq3 = iabs(q2_3 - 2 * q1_3 + q0_3);
    int dpq0 = dp0 + dq0;
    int dpq3 = dp3 + dq3;
    int dp   = dp0 + dp3;
    int dq   = dq0 + dq3;
    int d    = dpq0 + dpq3;
    if (d >= beta) return;

    /* §8.7.2.5.6 Strong filter decision */
    int dsam0 = (2 * dpq0 < (beta >> 2)) &&
                (iabs(p3_0 - p0_0) + iabs(q0_0 - q3_0) < (beta >> 3)) &&
                (iabs(p0_0 - q0_0) < ((5 * tc + 1) >> 1));
    int dsam3 = (2 * dpq3 < (beta >> 2)) &&
                (iabs(p3_3 - p0_3) + iabs(q0_3 - q3_3) < (beta >> 3)) &&
                (iabs(p0_3 - q0_3) < ((5 * tc + 1) >> 1));

    if (dsam0 && dsam3) {
        /* Strong filter (§8.7.2.5.7 Eq. 8-342..8-347) */
        int tc2 = 2 * tc;
        for (int k = 0; k < 4; k++) {
            uint16_t *r = p_base + k * step_line;
            int p3 = r[-4*step_pel], p2 = r[-3*step_pel], p1 = r[-2*step_pel], p0 = r[-1*step_pel];
            int q0 = r[ 0*step_pel], q1 = r[ 1*step_pel], q2 = r[ 2*step_pel], q3 = r[ 3*step_pel];
            r[-1*step_pel] = (uint16_t)clip3(p0 - tc2, p0 + tc2, (p2 + 2*p1 + 2*p0 + 2*q0 + q1 + 4) >> 3);
            r[-2*step_pel] = (uint16_t)clip3(p1 - tc2, p1 + tc2, (p2 + p1 + p0 + q0 + 2) >> 2);
            r[-3*step_pel] = (uint16_t)clip3(p2 - tc2, p2 + tc2, (2*p3 + 3*p2 + p1 + p0 + q0 + 4) >> 3);
            r[ 0*step_pel] = (uint16_t)clip3(q0 - tc2, q0 + tc2, (p1 + 2*p0 + 2*q0 + 2*q1 + q2 + 4) >> 3);
            r[ 1*step_pel] = (uint16_t)clip3(q1 - tc2, q1 + tc2, (p0 + q0 + q1 + q2 + 2) >> 2);
            r[ 2*step_pel] = (uint16_t)clip3(q2 - tc2, q2 + tc2, (p0 + q0 + q1 + 3*q2 + 2*q3 + 4) >> 3);
        }
    } else {
        /* Weak filter (§8.7.2.5.7 Eq. 8-348..8-355) */
        int dep = (dp < ((beta + (beta >> 1)) >> 3)) ? 1 : 0;
        int deq = (dq < ((beta + (beta >> 1)) >> 3)) ? 1 : 0;
        int tc_half = tc >> 1;
        for (int k = 0; k < 4; k++) {
            uint16_t *r = p_base + k * step_line;
            int p2 = r[-3*step_pel], p1 = r[-2*step_pel], p0 = r[-1*step_pel];
            int q0 = r[ 0*step_pel], q1 = r[ 1*step_pel], q2 = r[ 2*step_pel];
            int delta = (9 * (q0 - p0) - 3 * (q1 - p1) + 8) >> 4;
            if (iabs(delta) < 10 * tc) {
                delta = clip3(-tc, tc, delta);
                r[-1*step_pel] = (uint16_t)clip3(0, max_pel, p0 + delta);
                r[ 0*step_pel] = (uint16_t)clip3(0, max_pel, q0 - delta);
                if (dep) {
                    int dp1 = clip3(-tc_half, tc_half, (((p2 + p0 + 1) >> 1) - p1 + delta) >> 1);
                    r[-2*step_pel] = (uint16_t)clip3(0, max_pel, p1 + dp1);
                }
                if (deq) {
                    int dq1 = clip3(-tc_half, tc_half, (((q2 + q0 + 1) >> 1) - q1 - delta) >> 1);
                    r[ 1*step_pel] = (uint16_t)clip3(0, max_pel, q1 + dq1);
                }
            }
        }
    }
}

static void dbf_chroma_edge2(uint16_t *p_base, int step_pel, int step_line, int tc, int max_pel) {
    /* Filter 2 chroma lines (= 4 luma lines) */
    for (int k = 0; k < 2; k++) {
        uint16_t *r = p_base + k * step_line;
        int p1 = r[-2*step_pel], p0 = r[-1*step_pel];
        int q0 = r[ 0*step_pel], q1 = r[ 1*step_pel];
        int delta = clip3(-tc, tc, ((((q0 - p0) << 2) + p1 - q1 + 4) >> 3));
        r[-1*step_pel] = (uint16_t)clip3(0, max_pel, p0 + delta);
        r[ 0*step_pel] = (uint16_t)clip3(0, max_pel, q0 - delta);
    }
}

static void hevc_deblock_band(struct hevc_dec *dec, int y_start, int y_end) {
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_pps *pps = &dec->pps;
    const struct hevc_slice_hdr *sh = &dec->sh;
    int w = sps->width, h = sps->height;
    if (y_end > h) y_end = h;
    int sy = dec->cur_pic->stride_y, sc = dec->cur_pic->stride_c;
    int bd_y = sps->bit_depth_y, bd_c = sps->bit_depth_c;
    int max_y = (1 << bd_y) - 1, max_c = (1 << bd_c) - 1;
    int sh_y = bd_y - 8, sh_c = bd_c - 8;
    int cb_sh = sps->log2_min_cb_size;
    int cb_w  = sps->min_cb_w;

    /* Pass 1: Vertical Edges on 8-pixel luma grid in [y_start, y_end) */
    int pw = sps->min_pu_w;
    (void)pw;
    for (int y = y_start; y < y_end; y += 16) {
        int rows_left = y_end - y;
        if (rows_left >= 16) {
#ifndef HEVC_HOST_TEST
            int qy4_0 = y >> 2;
            const uint8_t *ev0 = dec->edge_v + qy4_0 * pw;
            const uint8_t *ev1 = ev0 + pw;
            const uint8_t *ev2 = ev1 + pw;
            const uint8_t *ev3 = ev2 + pw;
            for (int x = 8; x < w; x += 8) {
                int qx4 = x >> 2;
                if (((ev0[qx4] | ev1[qx4] | ev2[qx4] | ev3[qx4]) & 1U) == 0U) continue;
                int px4 = qx4 - 1;
                int bs[4], any_luma = 0;
                int32_t beta4[4] = {0, 0, 0, 0};
                int32_t tc4[4]   = {0, 0, 0, 0};
                int     qpl4[4]  = {0, 0, 0, 0};
                for (int s = 0; s < 4; s++) {
                    int qy4 = qy4_0 + s;
                    int b = compute_bs(dec, qx4, qy4, px4, qy4, 1);
                    bs[s] = b;
                    if (b == 0) continue;
                    int ys = y + s * 4;
                    int qp_q = (int)dec->qp_y_tab[(ys >> cb_sh) * cb_w + (x >> cb_sh)];
                    int qp_p = (int)dec->qp_y_tab[(ys >> cb_sh) * cb_w + ((x - 1) >> cb_sh)];
                    int qp_l = (qp_q + qp_p + 1) >> 1;
                    qpl4[s] = qp_l;
                    int q_beta = clip3(0, 51, qp_l + sh->beta_offset);
                    int q_tc   = clip3(0, 53, qp_l + 2 * (b - 1) + sh->tc_offset);
                    int beta   = (int)hevc_beta_table[q_beta] << sh_y;
                    int tc     = (int)hevc_tc_table[q_tc] << sh_y;
                    if (beta > 0 && tc > 0) {
                        beta4[s] = beta;
                        tc4[s]   = tc;
                        any_luma = 1;
                    }
                }
                if (any_luma) {
                    mvex_hevc_dbf_v_luma16(dec->cur_pic->y + y * sy + x, (size_t)sy * 2U,
                                           beta4, tc4, (uint32_t)max_y);
                }
                if ((x & 15) == 0) {
                    int32_t tcu4[4] = {0, 0, 0, 0};
                    int32_t tcv4[4] = {0, 0, 0, 0};
                    int any_c = 0;
                    for (int s = 0; s < 4; s++) {
                        if (bs[s] != 2) continue;
                        int qp_l = qpl4[s];
                        int qpi_cb = clip3(0, 57, qp_l + pps->cb_qp_offset);
                        int qpi_cr = clip3(0, 57, qp_l + pps->cr_qp_offset);
                        int q_cb = clip3(0, 53, hevc_qpc_table[qpi_cb] + 2 + sh->tc_offset);
                        int q_cr = clip3(0, 53, hevc_qpc_table[qpi_cr] + 2 + sh->tc_offset);
                        tcu4[s] = (int32_t)((int)hevc_tc_table[q_cb] << sh_c);
                        tcv4[s] = (int32_t)((int)hevc_tc_table[q_cr] << sh_c);
                        if (tcu4[s] | tcv4[s]) any_c = 1;
                    }
                    if (any_c) {
                        int xc = x >> 1, yc = y >> 1;
                        mvex_hevc_dbf_v_chroma8_uv(dec->cur_pic->u + yc * sc + xc,
                                                   dec->cur_pic->v + yc * sc + xc,
                                                   (size_t)sc * 2U, tcu4, tcv4, (uint32_t)max_c);
                    }
                }
            }
            continue;
#endif
        }
        int y_lim = (y + 16 < y_end) ? (y + 16) : y_end;
        for (int x = 8; x < w; x += 8) {
            int qx4 = x >> 2, px4 = qx4 - 1;
            for (int yy = y; yy < y_lim; yy += 4) {
                int qy4 = yy >> 2;
                int bs = compute_bs(dec, qx4, qy4, px4, qy4, 1);
                if (bs == 0) continue;

                int qp_q = (int)dec->qp_y_tab[(yy >> cb_sh) * cb_w + (x >> cb_sh)];
                int qp_p = (int)dec->qp_y_tab[(yy >> cb_sh) * cb_w + ((x - 1) >> cb_sh)];
                int qp_l = (qp_q + qp_p + 1) >> 1;

                int q_beta = clip3(0, 51, qp_l + sh->beta_offset);
                int q_tc   = clip3(0, 53, qp_l + 2 * (bs - 1) + sh->tc_offset);
                int beta   = (int)hevc_beta_table[q_beta] << sh_y;
                int tc     = (int)hevc_tc_table[q_tc] << sh_y;
                if (beta > 0 && tc > 0) {
                    dbf_luma_edge4(dec->cur_pic->y + yy * sy + x, 1, sy, beta, tc, max_y);
                }

                if (bs == 2 && (x & 15) == 0) {
                    int xc = x >> 1, yc = yy >> 1;
                    int qpi_cb = clip3(0, 57, qp_l + pps->cb_qp_offset);
                    int qpi_cr = clip3(0, 57, qp_l + pps->cr_qp_offset);
                    int q_cb = clip3(0, 53, hevc_qpc_table[qpi_cb] + 2 + sh->tc_offset);
                    int q_cr = clip3(0, 53, hevc_qpc_table[qpi_cr] + 2 + sh->tc_offset);
                    int tc_cb = (int)hevc_tc_table[q_cb] << sh_c;
                    int tc_cr = (int)hevc_tc_table[q_cr] << sh_c;
                    if (tc_cb > 0) dbf_chroma_edge2(dec->cur_pic->u + yc * sc + xc, 1, sc, tc_cb, max_c);
                    if (tc_cr > 0) dbf_chroma_edge2(dec->cur_pic->v + yc * sc + xc, 1, sc, tc_cr, max_c);
                }
            }
        }
    }

    /* Pass 2: Horizontal Edges on 8-pixel luma grid in [max(8, y_start), y_end) */
    int yh0 = (y_start == 0) ? 8 : y_start;
    for (int y = yh0; y < y_end; y += 8) {
        int qy4 = y >> 2, py4 = qy4 - 1;
        const uint8_t *eh_row = dec->edge_h + qy4 * pw;
        (void)eh_row;
        for (int x = 0; x < w; x += 16) {
            if (x + 16 <= w) {
#ifndef HEVC_HOST_TEST
                int qx4_0 = x >> 2;
                if (((eh_row[qx4_0] | eh_row[qx4_0 + 1] | eh_row[qx4_0 + 2] | eh_row[qx4_0 + 3]) & 1U) == 0U) continue;
                int bs[4], any_luma = 0;
                int32_t beta4[4] = {0, 0, 0, 0};
                int32_t tc4[4]   = {0, 0, 0, 0};
                int     qpl4[4]  = {0, 0, 0, 0};
                for (int s = 0; s < 4; s++) {
                    int qx4 = qx4_0 + s;
                    int b = compute_bs(dec, qx4, qy4, qx4, py4, 0);
                    bs[s] = b;
                    if (b == 0) continue;
                    int xs = x + s * 4;
                    int qp_q = (int)dec->qp_y_tab[(y >> cb_sh) * cb_w + (xs >> cb_sh)];
                    int qp_p = (int)dec->qp_y_tab[((y - 1) >> cb_sh) * cb_w + (xs >> cb_sh)];
                    int qp_l = (qp_q + qp_p + 1) >> 1;
                    qpl4[s] = qp_l;
                    int q_beta = clip3(0, 51, qp_l + sh->beta_offset);
                    int q_tc   = clip3(0, 53, qp_l + 2 * (b - 1) + sh->tc_offset);
                    int beta   = (int)hevc_beta_table[q_beta] << sh_y;
                    int tc     = (int)hevc_tc_table[q_tc] << sh_y;
                    if (beta > 0 && tc > 0) {
                        beta4[s] = beta;
                        tc4[s]   = tc;
                        any_luma = 1;
                    }
                }
                if (any_luma) {
                    mvex_hevc_dbf_h_luma16(dec->cur_pic->y + y * sy + x, (size_t)sy * 2U,
                                           beta4, tc4, (uint32_t)max_y);
                }
                if ((y & 15) == 0) {
                    int32_t tcu4[4] = {0, 0, 0, 0};
                    int32_t tcv4[4] = {0, 0, 0, 0};
                    int any_c = 0;
                    for (int s = 0; s < 4; s++) {
                        if (bs[s] != 2) continue;
                        int qp_l = qpl4[s];
                        int qpi_cb = clip3(0, 57, qp_l + pps->cb_qp_offset);
                        int qpi_cr = clip3(0, 57, qp_l + pps->cr_qp_offset);
                        int q_cb = clip3(0, 53, hevc_qpc_table[qpi_cb] + 2 + sh->tc_offset);
                        int q_cr = clip3(0, 53, hevc_qpc_table[qpi_cr] + 2 + sh->tc_offset);
                        tcu4[s] = (int32_t)((int)hevc_tc_table[q_cb] << sh_c);
                        tcv4[s] = (int32_t)((int)hevc_tc_table[q_cr] << sh_c);
                        if (tcu4[s] | tcv4[s]) any_c = 1;
                    }
                    if (any_c) {
                        int xc = x >> 1, yc = y >> 1;
                        mvex_hevc_dbf_h_chroma8_uv(dec->cur_pic->u + yc * sc + xc,
                                                   dec->cur_pic->v + yc * sc + xc,
                                                   (size_t)sc * 2U, tcu4, tcv4, (uint32_t)max_c);
                    }
                }
                continue;
#endif
            }
            int x_end = (x + 16 < w) ? (x + 16) : w;
            for (int xx = x; xx < x_end; xx += 4) {
                int qx4 = xx >> 2;
                int bs = compute_bs(dec, qx4, qy4, qx4, py4, 0);
                if (bs == 0) continue;

                int qp_q = (int)dec->qp_y_tab[(y >> cb_sh) * cb_w + (xx >> cb_sh)];
                int qp_p = (int)dec->qp_y_tab[((y - 1) >> cb_sh) * cb_w + (xx >> cb_sh)];
                int qp_l = (qp_q + qp_p + 1) >> 1;

                int q_beta = clip3(0, 51, qp_l + sh->beta_offset);
                int q_tc   = clip3(0, 53, qp_l + 2 * (bs - 1) + sh->tc_offset);
                int beta   = (int)hevc_beta_table[q_beta] << sh_y;
                int tc     = (int)hevc_tc_table[q_tc] << sh_y;
                if (beta > 0 && tc > 0) {
                    dbf_luma_edge4(dec->cur_pic->y + y * sy + xx, sy, 1, beta, tc, max_y);
                }

                if (bs == 2 && (y & 15) == 0) {
                    int xc = xx >> 1, yc = y >> 1;
                    int qpi_cb = clip3(0, 57, qp_l + pps->cb_qp_offset);
                    int qpi_cr = clip3(0, 57, qp_l + pps->cr_qp_offset);
                    int q_cb = clip3(0, 53, hevc_qpc_table[qpi_cb] + 2 + sh->tc_offset);
                    int q_cr = clip3(0, 53, hevc_qpc_table[qpi_cr] + 2 + sh->tc_offset);
                    int tc_cb = (int)hevc_tc_table[q_cb] << sh_c;
                    int tc_cr = (int)hevc_tc_table[q_cr] << sh_c;
                    if (tc_cb > 0) dbf_chroma_edge2(dec->cur_pic->u + yc * sc + xc, sc, 1, tc_cb, max_c);
                    if (tc_cr > 0) dbf_chroma_edge2(dec->cur_pic->v + yc * sc + xc, sc, 1, tc_cr, max_c);
                }
            }
        }
    }
}

void hevc_deblock_ctu_row(struct hevc_dec *dec, int cy) {
    int ctb = dec->sps.ctb_size;
    int y0 = cy * ctb;
    int y1 = y0 + ctb;
    if (y1 > dec->sps.height) y1 = dec->sps.height;
    hevc_deblock_band(dec, y0, y1);
}

void hevc_deblock_frame(struct hevc_dec *dec) {
    hevc_deblock_band(dec, 0, dec->sps.height);
}

/* =========================================================================
 * §8.7.3 SAMPLE ADAPTIVE OFFSET (L2-Resident Rolling Strip + 512-bit MVEX!)
 * ========================================================================= */
static void sao_filter_plane_row(uint16_t *plane, uint16_t *strip, int stride,
                                 int pic_w, int pic_h, int ctb_w, int ctb_sz,
                                 const struct hevc_sao_ctu *sao_ctu, int ry, int c_idx, int bd) {
    static const int8_t eo_dx[4][2] = { { -1, 1 }, {  0, 0 }, { -1, 1 }, {  1, -1 } };
    static const int8_t eo_dy[4][2] = { {  0, 0 }, { -1, 1 }, { -1, 1 }, { -1,  1 } };
#ifdef HEVC_HOST_TEST
    static const uint8_t edge_lut[5] = { 1, 2, 0, 3, 4 };
#endif
    int max_pel = (1 << bd) - 1;
    int bo_shift = bd - 5;
    size_t row_bytes = (size_t)stride * sizeof(uint16_t);

    int y0 = ry * ctb_sz;
    int y1 = (y0 + ctb_sz < pic_h) ? (y0 + ctb_sz) : pic_h;
    int bh = y1 - y0;

    /* Quick check: skip entire CTU row if no CTU in this row uses SAO for c_idx */
    int any_sao = 0;
    for (int rx = 0; rx < ctb_w; rx++) {
        if (sao_ctu[ry * ctb_w + rx].type_idx[c_idx] != 0) { any_sao = 1; break; }
    }
    if (!any_sao) {
        hevc_memcpy(strip, plane + (y1 - 1) * stride, row_bytes);
        return;
    }

    int copy_rows = bh + ((y1 < pic_h) ? 1 : 0);
    hevc_memcpy(strip + stride, plane + y0 * stride, (size_t)copy_rows * row_bytes);

    for (int rx = 0; rx < ctb_w; rx++) {
        const struct hevc_sao_ctu *sc = &sao_ctu[ry * ctb_w + rx];
        int type = (int)sc->type_idx[c_idx];
        if (type == 0) continue;

        int x0 = rx * ctb_sz;
        int x1 = (x0 + ctb_sz < pic_w) ? (x0 + ctb_sz) : pic_w;

        if (type == 1) {
#ifndef HEVC_HOST_TEST
            int32_t off4[4] = {
                (int32_t)sc->offset[c_idx][0], (int32_t)sc->offset[c_idx][1],
                (int32_t)sc->offset[c_idx][2], (int32_t)sc->offset[c_idx][3]
            };
            uint32_t w = (uint32_t)(x1 - x0);
            for (int y = y0; y < y1; y++) {
                const uint16_t *sr = strip + (1 + y - y0) * stride + x0;
                uint16_t       *dr = plane + y * stride + x0;
                mvex_hevc_sao_bo_row(dr, sr, w, (uint32_t)bo_shift,
                                     (uint32_t)sc->band_pos[c_idx], off4, (uint32_t)max_pel);
            }
#else
            int16_t lut[32];
            for (int k = 0; k < 32; k++) lut[k] = 0;
            int bp = (int)sc->band_pos[c_idx];
            for (int k = 0; k < 4; k++) lut[(bp + k) & 31] = (int16_t)sc->offset[c_idx][k];
            for (int y = y0; y < y1; y++) {
                const uint16_t *sr = strip + (1 + y - y0) * stride;
                uint16_t       *dr = plane + y * stride;
                for (int x = x0; x < x1; x++) {
                    int v = (int)sr[x];
                    dr[x] = (uint16_t)clip3(0, max_pel, v + (int)lut[v >> bo_shift]);
                }
            }
#endif
        } else if (type == 2) {
            int ec = (int)sc->eo_class[c_idx] & 3;
            int dx0 = eo_dx[ec][0], dy0 = eo_dy[ec][0];
            int dx1 = eo_dx[ec][1], dy1 = eo_dy[ec][1];
#ifndef HEVC_HOST_TEST
            int32_t eo_lut[16] __attribute__((aligned(64))) = {
                (int32_t)sc->offset[c_idx][0], (int32_t)sc->offset[c_idx][1], 0,
                (int32_t)sc->offset[c_idx][2], (int32_t)sc->offset[c_idx][3],
                0,0,0,0,0,0,0,0,0,0,0
            };
            int xs = (x0 == 0 && (dx0 < 0 || dx1 < 0)) ? 1 : x0;
            int xe = (x1 == pic_w && (dx0 > 0 || dx1 > 0)) ? (pic_w - 1) : x1;
            uint32_t w = (xe > xs) ? (uint32_t)(xe - xs) : 0U;
            for (int y = y0; y < y1; y++) {
                int ny0 = y + dy0, ny1 = y + dy1;
                if (ny0 < 0 || ny0 >= pic_h || ny1 < 0 || ny1 >= pic_h) continue;
                const uint16_t *sr  = strip + (1 + y   - y0) * stride + xs;
                const uint16_t *sr0 = strip + (1 + ny0 - y0) * stride + xs + dx0;
                const uint16_t *sr1 = strip + (1 + ny1 - y0) * stride + xs + dx1;
                uint16_t       *dr  = plane + y * stride + xs;
                mvex_hevc_sao_eo_row(dr, sr, sr0, sr1, w, eo_lut, (uint32_t)max_pel);
            }
#else
            int16_t off5[5] = { 0, sc->offset[c_idx][0], sc->offset[c_idx][1],
                                   sc->offset[c_idx][2], sc->offset[c_idx][3] };
            for (int y = y0; y < y1; y++) {
                int ny0 = y + dy0, ny1 = y + dy1;
                if (ny0 < 0 || ny0 >= pic_h || ny1 < 0 || ny1 >= pic_h) continue;
                const uint16_t *sr  = strip + (1 + y   - y0) * stride;
                const uint16_t *sr0 = strip + (1 + ny0 - y0) * stride;
                const uint16_t *sr1 = strip + (1 + ny1 - y0) * stride;
                uint16_t       *dr  = plane + y * stride;
                int xs = (x0 == 0 && (dx0 < 0 || dx1 < 0)) ? 1 : x0;
                int xe = (x1 == pic_w && (dx0 > 0 || dx1 > 0)) ? (pic_w - 1) : x1;
                for (int x = xs; x < xe; x++) {
                    int v  = (int)sr[x];
                    int n0 = (int)sr0[x + dx0];
                    int n1 = (int)sr1[x + dx1];
                    int s0 = (v > n0) - (v < n0);
                    int s1 = (v > n1) - (v < n1);
                    int ei = (int)edge_lut[2 + s0 + s1];
                    dr[x] = (uint16_t)clip3(0, max_pel, v + (int)off5[ei]);
                }
            }
#endif
        }
    }

    hevc_memcpy(strip, strip + bh * stride, row_bytes);
}

void hevc_sao_ctu_row(struct hevc_dec *dec, int ry) {
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_slice_hdr *sh = &dec->sh;
    int sy = dec->cur_pic->stride_y, sc = dec->cur_pic->stride_c;
    if (sh->sao_luma_flag) {
        sao_filter_plane_row(dec->cur_pic->y, dec->sao_tmp_y, sy,
                             sps->width, sps->height, sps->ctb_w, sps->ctb_size,
                             dec->sao_ctu, ry, 0, sps->bit_depth_y);
    }
    if (sh->sao_chroma_flag) {
        sao_filter_plane_row(dec->cur_pic->u, dec->sao_tmp_u, sc,
                             sps->width >> 1, sps->height >> 1, sps->ctb_w, sps->ctb_size >> 1,
                             dec->sao_ctu, ry, 1, sps->bit_depth_c);
        sao_filter_plane_row(dec->cur_pic->v, dec->sao_tmp_v, sc,
                             sps->width >> 1, sps->height >> 1, sps->ctb_w, sps->ctb_size >> 1,
                             dec->sao_ctu, ry, 2, sps->bit_depth_c);
    }
}

void hevc_sao_frame(struct hevc_dec *dec) {
    for (int ry = 0; ry < dec->sps.ctb_h; ry++) {
        hevc_sao_ctu_row(dec, ry);
    }
}
