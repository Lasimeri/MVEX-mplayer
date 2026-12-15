/*
 * knc/hevc/hevc_slice.c -- From-Scratch ITU-T H.265 §7.3.8 Slice Data & CTU Syntax Decoder.
 *
 * Decodes SAO, coding_quadtree, coding_unit, prediction_unit, mvd_coding, transform_tree,
 * transform_unit, and residual_coding in pure freestanding C (zero libc, zero x87, zero float).
 */
#include "hevc.h"
#include "hevc_tables.h"

#ifdef HEVC_HOST_TEST
#include <string.h>
#define hevc_memzero(p, n) memset((p), 0, (n))
#define hevc_memzero64(p, n) memset((p), 0, (n))
static inline void hevc_spin_yield(void) { __asm__ volatile("nop" ::: "memory"); }
#else
#include "knc_rt.h"
#include "mvex_kernels.h"
#define hevc_memzero(p, n) knc_memzero((p), (n))
#define hevc_memzero64(p, n) mvex_memset_zero((p), (((size_t)(n) + 63U) & ~(size_t)63U))
static inline void hevc_spin_yield(void) {
    uint32_t cyc = 256U;
    __asm__ volatile("delay %0" : "+r"(cyc) :: "memory");
}
#endif

static inline int clip3(int lo, int hi, int v) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

/* ==== 4-Thread CTU-Row Pipeline Emitters (only active when dec->pipe != NULL) ==== */
static inline void pipe_emit_cmd(struct hevc_dec *dec, uint8_t kind, uint8_t c_idx,
                                 uint8_t log2_sz, uint8_t param, int x, int y, int w, int h, uint32_t aux) {
    struct hevc_pipe *pp = dec->pipe;
    struct hevc_pipe_row *row = &pp->rows[pp->cur_ry & (HEVC_PIPE_SLOTS - 1)];
    if (row->num_cmds < HEVC_PIPE_MAX_CMDS) {
        struct hevc_rcmd *cmd = &row->cmds[row->num_cmds++];
        cmd->kind    = kind;
        cmd->c_idx   = c_idx;
        cmd->log2_sz = log2_sz;
        cmd->param   = param;
        cmd->x       = (int16_t)x;
        cmd->y       = (int16_t)y;
        cmd->w       = (int16_t)w;
        cmd->h       = (int16_t)h;
        cmd->aux     = aux;
    }
}

static inline void pipe_emit_inter(struct hevc_dec *dec, int x, int y, int w, int h,
                                   const struct hevc_mvf *mvf) {
    struct hevc_pipe *pp = dec->pipe;
    struct hevc_pipe_row *row = &pp->rows[pp->cur_ry & (HEVC_PIPE_SLOTS - 1)];
    if (row->num_mvfs < HEVC_PIPE_MAX_MVFS) {
        uint32_t mi = row->num_mvfs++;
        row->mvfs[mi] = *mvf;
        pipe_emit_cmd(dec, RCMD_INTER, 0, 0, 0, x, y, w, h, mi);
    }
}

static inline void mark_tu_avail_serial(struct hevc_dec *dec, int x0, int y0, int w, int h) {
    int pw = dec->sps.min_pu_w;
    int x4 = x0 >> 2, y4 = y0 >> 2, w4 = w >> 2, h4 = h >> 2;
    for (int dy = 0; dy < h4; dy++) {
        uint8_t *ry = dec->tu_avail_y + (y4 + dy) * pw + x4;
        uint8_t *rc = dec->tu_avail_c + (y4 + dy) * pw + x4;
        for (int dx = 0; dx < w4; dx++) { ry[dx] = 1U; rc[dx] = 1U; }
    }
}

/* ==== §7.3.8.3 SAO Syntax ==== */
static void decode_sao_ctu(struct hevc_dec *dec, int rx, int ry) {
    struct hevc_cabac *c = &dec->cabac;
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_slice_hdr *sh = &dec->sh;
    struct hevc_sao_ctu *sao = &dec->sao_ctu[ry * sps->ctb_w + rx];
    hevc_memzero(sao, sizeof(*sao));

    int merge_left = 0, merge_up = 0;
    if (rx > 0) merge_left = hevc_cabac_decode_bin(c, CTX_SAO_MERGE);
    if (!merge_left && ry > 0) merge_up = hevc_cabac_decode_bin(c, CTX_SAO_MERGE);

    if (merge_left) {
        *sao = dec->sao_ctu[ry * sps->ctb_w + (rx - 1)];
        return;
    }
    if (merge_up) {
        *sao = dec->sao_ctu[(ry - 1) * sps->ctb_w + rx];
        return;
    }

    for (int c_idx = 0; c_idx < 3; c_idx++) {
        if ((c_idx == 0 && !sh->sao_luma_flag) || (c_idx > 0 && !sh->sao_chroma_flag)) {
            continue;
        }
        int bd = (c_idx == 0) ? sps->bit_depth_y : sps->bit_depth_c;
        int c_max = (1 << ((bd < 10 ? bd : 10) - 5)) - 1;
        int offset_shift = bd - (bd < 10 ? bd : 10);

        if (c_idx == 0 || c_idx == 1) {
            int b0 = hevc_cabac_decode_bin(c, CTX_SAO_TYPE);
            int type = 0;
            if (b0) type = hevc_cabac_decode_bypass(c) ? 2 : 1;
            sao->type_idx[c_idx] = (uint8_t)type;
            if (c_idx == 1) sao->type_idx[2] = (uint8_t)type;
        }
        int type = (int)sao->type_idx[c_idx];
        if (type == 0) continue;

        int abs_off[4];
        for (int i = 0; i < 4; i++) {
            int v = 0;
            while (v < c_max && hevc_cabac_decode_bypass(c)) v++;
            abs_off[i] = v;
        }
        if (type == 1) {
            /* Band Offset */
            for (int i = 0; i < 4; i++) {
                int sgn = (abs_off[i] > 0) ? hevc_cabac_decode_bypass(c) : 0;
                sao->offset[c_idx][i] = (int8_t)((sgn ? -abs_off[i] : abs_off[i]) << offset_shift);
            }
            sao->band_pos[c_idx] = (uint8_t)hevc_cabac_decode_bypass_bins(c, 5);
        } else {
            /* Edge Offset: off[0,1] positive, off[2,3] negative! */
            sao->offset[c_idx][0] = (int8_t)( abs_off[0] << offset_shift);
            sao->offset[c_idx][1] = (int8_t)( abs_off[1] << offset_shift);
            sao->offset[c_idx][2] = (int8_t)(-abs_off[2] << offset_shift);
            sao->offset[c_idx][3] = (int8_t)(-abs_off[3] << offset_shift);
            if (c_idx == 0 || c_idx == 1) {
                uint8_t ec = (uint8_t)hevc_cabac_decode_bypass_bins(c, 2);
                sao->eo_class[c_idx] = ec;
                if (c_idx == 1) sao->eo_class[2] = ec;
            }
        }
    }
}

/* ==== §7.3.8.9 MVD Coding ==== */
static void decode_mvd(struct hevc_cabac *c, struct hevc_mv *out) {
    int gt0_x = hevc_cabac_decode_bin(c, CTX_MVD_GT0);
    int gt0_y = hevc_cabac_decode_bin(c, CTX_MVD_GT0);
    int gt1_x = gt0_x ? hevc_cabac_decode_bin(c, CTX_MVD_GT1) : 0;
    int gt1_y = gt0_y ? hevc_cabac_decode_bin(c, CTX_MVD_GT1) : 0;

    int ax = 0, ay = 0;
    if (gt0_x) {
        ax = 1;
        if (gt1_x) {
            /* EG1 bypass (order k=1): unary prefix p, then (p+1) suffix bits */
            int p = 0;
            while (hevc_cabac_decode_bypass(c) && p < 20) p++;
            uint32_t suf = hevc_cabac_decode_bypass_bins(c, p + 1);
            ax = 2 + (int)((((1U << p) - 1U) << 1) + suf);
        }
        if (hevc_cabac_decode_bypass(c)) ax = -ax;
    }
    if (gt0_y) {
        ay = 1;
        if (gt1_y) {
            int p = 0;
            while (hevc_cabac_decode_bypass(c) && p < 20) p++;
            uint32_t suf = hevc_cabac_decode_bypass_bins(c, p + 1);
            ay = 2 + (int)((((1U << p) - 1U) << 1) + suf);
        }
        if (hevc_cabac_decode_bypass(c)) ay = -ay;
    }
    out->x = (int16_t)ax;
    out->y = (int16_t)ay;
}

/* ==== §8.6.1 Quantization Group QP Prediction & cu_qp_delta ==== */
static int derive_qp_y_pred(const struct hevc_dec *dec) {
    const struct hevc_sps *sps = &dec->sps;
    int qx = dec->qg_x, qy = dec->qg_y;
    int ctb_sh = sps->log2_ctb_size;
    int cb_sh  = sps->log2_min_cb_size;
    int cb_w   = sps->min_cb_w;

    int qp_prev = dec->cur_qp_y;
    int qp_a = qp_prev, qp_b = qp_prev;
    if (qx > 0 && ((qx - 1) >> ctb_sh) == (qx >> ctb_sh)) {
        qp_a = (int)dec->qp_y_tab[(qy >> cb_sh) * cb_w + ((qx - 1) >> cb_sh)];
    }
    if (qy > 0 && ((qy - 1) >> ctb_sh) == (qy >> ctb_sh)) {
        qp_b = (int)dec->qp_y_tab[((qy - 1) >> cb_sh) * cb_w + (qx >> cb_sh)];
    }
    return (qp_a + qp_b + 1) >> 1;
}

static void decode_cu_qp_delta(struct hevc_dec *dec) {
    struct hevc_cabac *c = &dec->cabac;
    int prefix = 0;
    while (prefix < 5) {
        int bin = hevc_cabac_decode_bin(c, CTX_CU_QP_DELTA_ABS + (prefix > 0 ? 1 : 0));
        if (!bin) break;
        prefix++;
    }
    int abs_val = prefix;
    if (prefix == 5) {
        int k = 0;
        while (hevc_cabac_decode_bypass(c) && k < 16) k++;
        uint32_t suf = (k > 0) ? hevc_cabac_decode_bypass_bins(c, k) : 0U;
        abs_val = 5 + (int)(((1U << k) - 1U) + suf);
    }
    int delta = abs_val;
    if (abs_val > 0 && hevc_cabac_decode_bypass(c)) delta = -delta;

    int qpred = derive_qp_y_pred(dec);
    int bdo   = dec->sps.qp_bd_offset_y;
    int mod   = 52 + bdo;
    dec->cur_qp_y = ((qpred + delta + 52 + 2 * bdo) % mod) - bdo;
    dec->cu_qp_delta_coded = 1;
}

/* Branchless §9.3.4.2.5 sig_coeff_flag base offset LUT indexed by [prev_csbf][yp*4 + xp] */
static const uint8_t hevc_sig_ctx_sub[4][16] = {
    { 2, 1, 1, 0,  1, 1, 0, 0,  1, 0, 0, 0,  0, 0, 0, 0 },
    { 2, 2, 2, 2,  1, 1, 1, 1,  0, 0, 0, 0,  0, 0, 0, 0 },
    { 2, 1, 0, 0,  2, 1, 0, 0,  2, 1, 0, 0,  2, 1, 0, 0 },
    { 2, 2, 2, 2,  2, 2, 2, 2,  2, 2, 2, 2,  2, 2, 2, 2 }
};

/* ==== §7.3.8.11 Residual Coding + §8.6.3 Dequantization + §8.6.4 Inverse Transform + Add ==== */
static void decode_residual_and_add(struct hevc_dec *dec, int x0, int y0, int log2_sz,
                                    int c_idx, int is_intra, int intra_mode) {
    struct hevc_cabac *c = &dec->cabac;
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_pps *pps = &dec->pps;
    const struct hevc_slice_hdr *sh = &dec->sh;
    int n = 1 << log2_sz;
    int n2 = n * n;

    int tx_skip = 0;
    if (pps->transform_skip_enabled && log2_sz == 2) {
        tx_skip = hevc_cabac_decode_bin(c, (c_idx == 0) ? CTX_TX_SKIP_Y : CTX_TX_SKIP_C);
    }

    /* Decode last_sig_coeff_x / last_sig_coeff_y (§9.3.4.2.3) */
    int max_pfx = (log2_sz << 1) - 1;
    int ctx_off, ctx_sh;
    if (c_idx == 0) {
        ctx_off = 3 * (log2_sz - 2) + ((log2_sz - 1) >> 2);
        ctx_sh  = (log2_sz + 1) >> 2;
    } else {
        ctx_off = 15;
        ctx_sh  = log2_sz - 2;
    }

    int last_x = 0;
    while (last_x < max_pfx) {
        if (!hevc_cabac_decode_bin(c, CTX_LAST_SIG_X + ctx_off + (last_x >> ctx_sh))) break;
        last_x++;
    }
    int last_y = 0;
    while (last_y < max_pfx) {
        if (!hevc_cabac_decode_bin(c, CTX_LAST_SIG_Y + ctx_off + (last_y >> ctx_sh))) break;
        last_y++;
    }
    if (last_x > 3) {
        int nb = (last_x - 2) >> 1;
        uint32_t suf = hevc_cabac_decode_bypass_bins(c, nb);
        last_x = ((2 + (last_x & 1)) << nb) + (int)suf;
    }
    if (last_y > 3) {
        int nb = (last_y - 2) >> 1;
        uint32_t suf = hevc_cabac_decode_bypass_bins(c, nb);
        last_y = ((2 + (last_y & 1)) << nb) + (int)suf;
    }

    /* Scan order (§7.3.8.11): 0=diag, 1=horiz, 2=vert */
    int scan_idx = 0;
    if (is_intra && (log2_sz == 2 || (log2_sz == 3 && c_idx == 0))) {
        if (intra_mode >= 6 && intra_mode <= 14)       scan_idx = 2; /* vertical scan */
        else if (intra_mode >= 22 && intra_mode <= 30) scan_idx = 1; /* horizontal scan */
    }
    if (scan_idx == 2) {
        int tmp = last_x; last_x = last_y; last_y = tmp;
    }

    /* Locate last sub-block & last coefficient scan position inside it */
    int sb_w = 1 << (log2_sz - 2); /* 1, 2, 4, or 8 */
    int last_xs = last_x >> 2, last_ys = last_y >> 2;
    int last_xp = last_x & 3,  last_yp = last_y & 3;

    int last_scan_pos = (int)hevc_inv_scan_4x4[scan_idx][(last_yp << 2) | last_xp];
    int last_sb_idx = 0;
    if (sb_w == 2)      last_sb_idx = (int)hevc_inv_scan_2x2[scan_idx][(last_ys << 1) | last_xs];
    else if (sb_w == 4) last_sb_idx = (int)hevc_inv_scan_4x4[scan_idx][(last_ys << 2) | last_xs];
    else if (sb_w == 8) last_sb_idx = (int)hevc_inv_scan_8x8[scan_idx][(last_ys << 3) | last_xs];

    /* QP & Dequantization parameters (§8.6.1, §8.6.3) */
    int bd = (c_idx == 0) ? sps->bit_depth_y : sps->bit_depth_c;
    int qp;
    if (c_idx == 0) {
        qp = dec->cur_qp_y + sps->qp_bd_offset_y;
    } else {
        int off = (c_idx == 1) ? (pps->cb_qp_offset + sh->slice_cb_qp_offset)
                               : (pps->cr_qp_offset + sh->slice_cr_qp_offset);
        int qpi = clip3(-sps->qp_bd_offset_c, 57, dec->cur_qp_y + off);
        int qpc = (qpi < 0) ? qpi : (int)hevc_qpc_table[qpi];
        qp = qpc + sps->qp_bd_offset_c;
    }
    int dq_scale = hevc_level_scale[qp % 6];
    int dq_shl   = qp / 6;
    int dq_shr   = bd + log2_sz - 9; /* BitDepth + Log2(nTbS) - 5 - 4 (m=16) */
    int dq_rnd   = (dq_shr > 0) ? (1 << (dq_shr - 1)) : 0;

    int16_t *coeffs = dec->coeff_buf;
    struct hevc_pipe_row *prow = dec->pipe ? &dec->pipe->rows[dec->pipe->cur_ry & (HEVC_PIPE_SLOTS - 1)] : (struct hevc_pipe_row *)0;
    uint32_t nz_start = prow ? prow->num_nz : 0U;
    if (!prow) {
        if (n2 >= 32) {
            hevc_memzero64(coeffs, (size_t)n2 * sizeof(int16_t));
        } else {
            uint64_t *q = (uint64_t *)coeffs;
            q[0] = 0ULL; q[1] = 0ULL; q[2] = 0ULL; q[3] = 0ULL;
        }
    }

    uint64_t coded_sb_mask = 0ULL;
    const uint8_t (*scan4)[2] = hevc_scan_4x4[scan_idx];
    const int c_sig_base = (c_idx == 0) ? CTX_SIG_COEFF : (CTX_SIG_COEFF + 27);
    const int sb_sig_off = (c_idx == 0)
        ? ((log2_sz == 3) ? ((scan_idx == 0) ? 9 : 15) : 21)
        : ((log2_sz == 3) ? 9 : 12);
    const int csbf_base_ctx = CTX_CODED_SUBBLK + (c_idx > 0 ? 2 : 0);

    int last_gt1_ctx = 1;
    int last_gt1_flag = 0;
    int first_sb_gt1 = 1;

    for (int i = last_sb_idx; i >= 0; i--) {
        int xs = 0, ys = 0;
        if (sb_w == 2)      { xs = hevc_scan_2x2[scan_idx][i][0]; ys = hevc_scan_2x2[scan_idx][i][1]; }
        else if (sb_w == 4) { xs = hevc_scan_4x4[scan_idx][i][0]; ys = hevc_scan_4x4[scan_idx][i][1]; }
        else if (sb_w == 8) { xs = hevc_scan_8x8[scan_idx][i][0]; ys = hevc_scan_8x8[scan_idx][i][1]; }

        int sb_bit = (ys << 3) | xs;
        int csbf_r = (xs + 1 < sb_w) ? (int)((coded_sb_mask >> (sb_bit + 1)) & 1ULL) : 0;
        int csbf_b = (ys + 1 < sb_w) ? (int)((coded_sb_mask >> (sb_bit + 8)) & 1ULL) : 0;
        int infer_dc = 0;
        int is_coded = 1;

        if (i < last_sb_idx && i > 0) {
            is_coded = hevc_cabac_decode_bin(c, csbf_base_ctx + ((csbf_r | csbf_b) ? 1 : 0));
            infer_dc = 1;
        }
        if (!is_coded) continue;
        coded_sb_mask |= (1ULL << sb_bit);

        /* sig_coeff_flag pass -> compact sig_pos[0..sig_cnt-1] in reverse scan order! */
        int prev_csbf = csbf_r + (csbf_b << 1);
        const uint8_t *sig_lut = hevc_sig_ctx_sub[prev_csbf];
        uint8_t sig_pos[16];
        int sig_cnt = 0;
        int start_k = (i == last_sb_idx) ? last_scan_pos : 15;

        if (log2_sz == 2) {
            for (int k = start_k; k >= 0; k--) {
                if (i == last_sb_idx && k == last_scan_pos) {
                    sig_pos[sig_cnt++] = (uint8_t)k;
                } else {
                    int xp = scan4[k][0], yp = scan4[k][1];
                    if (hevc_cabac_decode_bin(c, c_sig_base + (int)hevc_sig_ctx_4x4[(yp << 2) | xp])) {
                        sig_pos[sig_cnt++] = (uint8_t)k;
                    }
                }
            }
        } else {
            int sub_ctx_base = c_sig_base + sb_sig_off + ((c_idx == 0 && (xs + ys > 0)) ? 3 : 0);
            for (int k = start_k; k >= 0; k--) {
                if (i == last_sb_idx && k == last_scan_pos) {
                    sig_pos[sig_cnt++] = (uint8_t)k;
                } else if (k == 0 && infer_dc && sig_cnt == 0) {
                    sig_pos[sig_cnt++] = 0;
                } else {
                    int xp = scan4[k][0], yp = scan4[k][1];
                    int ctx_id = (i == 0 && k == 0) ? c_sig_base : (sub_ctx_base + (int)sig_lut[(yp << 2) | xp]);
                    if (hevc_cabac_decode_bin(c, ctx_id)) {
                        sig_pos[sig_cnt++] = (uint8_t)k;
                        infer_dc = 0;
                    }
                }
            }
        }
        if (sig_cnt == 0) continue;

        /* coeff_abs_level_greater1_flag pass (§9.3.4.2.6) over compact sig_pos[0..sig_cnt-1] */
        int ctx_set = (i == 0 || c_idx > 0) ? 0 : 2;
        if (first_sb_gt1) {
            last_gt1_ctx = 1;
            first_sb_gt1 = 0;
        } else if (last_gt1_ctx > 0) {
            if (last_gt1_flag) last_gt1_ctx = 0;
            else               last_gt1_ctx++;
        }
        if (last_gt1_ctx == 0) ctx_set++;
        int gt1_ctx = 1;
        int gt1_base = CTX_COEFF_GT1 + ctx_set * 4 + (c_idx > 0 ? 16 : 0);

        uint8_t gt1[8];
        int gt1_lim = (sig_cnt < 8) ? sig_cnt : 8;
        int first_gt1_m = -1;
        for (int m = 0; m < gt1_lim; m++) {
            int f = hevc_cabac_decode_bin(c, gt1_base + (gt1_ctx < 3 ? gt1_ctx : 3));
            gt1[m] = (uint8_t)f;
            if (f && first_gt1_m < 0) first_gt1_m = m;
            last_gt1_ctx  = gt1_ctx;
            last_gt1_flag = f;
            if (gt1_ctx > 0) {
                if (f) gt1_ctx = 0;
                else   gt1_ctx++;
            }
        }

        /* coeff_abs_level_greater2_flag pass (§9.3.4.2.7) */
        int gt2_val = 0;
        if (first_gt1_m >= 0) {
            gt2_val = hevc_cabac_decode_bin(c, CTX_COEFF_GT2 + ctx_set + (c_idx > 0 ? 4 : 0));
        }

        /* coeff_sign_flag pass: ONE batched bypass call for all sig_cnt signs! */
        uint32_t sign_bits = hevc_cabac_decode_bypass_bins(c, sig_cnt);

        /* coeff_abs_level_remaining pass (§9.3.3.10 Golomb-Rice) + Dequantize */
        int rice = 0;
        int base_x = xs << 2, base_y = ys << 2;
        for (int m = 0; m < sig_cnt; m++) {
            int level = 1;
            int need_rem = 0;
            if (m < 8) {
                level += (int)gt1[m];
                if (m == first_gt1_m) {
                    level += gt2_val;
                    if (gt2_val) need_rem = 1;
                } else if (gt1[m]) {
                    need_rem = 1;
                }
            } else {
                need_rem = 1;
            }

            if (need_rem) {
                int p = 0;
                while (hevc_cabac_decode_bypass(c) && p < 31) p++;
                int rem;
                if (p < 4) {
                    uint32_t suf = (rice > 0) ? hevc_cabac_decode_bypass_bins(c, rice) : 0U;
                    rem = (p << rice) + (int)suf;
                } else {
                    int eg_k = p - 3 + rice;
                    uint32_t suf = hevc_cabac_decode_bypass_bins(c, eg_k);
                    rem = (((1 << (p - 3)) + 2) << rice) + (int)suf;
                }
                level += rem;
                if (level > (3 << rice) && rice < 4) rice++;
            }
            if ((sign_bits >> (sig_cnt - 1 - m)) & 1U) level = -level;

            /* Exact §8.6.3 Dequantization */
            int64_t scaled = ((int64_t)level * dq_scale) << dq_shl;
            int d = clip3(-32768, 32767, (int)((scaled + dq_rnd) >> dq_shr));

            int k = (int)sig_pos[m];
            int xc = base_x + (int)scan4[k][0];
            int yc = base_y + (int)scan4[k][1];
            if (prow) {
                if (prow->num_nz < HEVC_PIPE_MAX_NZ) {
                    prow->nz[prow->num_nz].idx = (uint16_t)(yc * n + xc);
                    prow->nz[prow->num_nz].val = (int16_t)d;
                    prow->num_nz++;
                }
            } else {
                coeffs[yc * n + xc] = (int16_t)d;
            }
        }
    }

    if (prow) {
        uint8_t flags = (uint8_t)(((is_intra && c_idx == 0 && log2_sz == 2) ? 1U : 0U) |
                                  (tx_skip ? 2U : 0U) |
                                  ((bd == 10) ? 4U : 0U));
        uint32_t nnz = prow->num_nz - nz_start;
        pipe_emit_cmd(dec, RCMD_IDCT, (uint8_t)c_idx, (uint8_t)log2_sz, flags,
                      x0, y0, (int)nnz, 0, nz_start);
        return;
    }

    /* Execute Inverse Transform + Residual Add directly onto current picture plane */
    uint16_t *plane = (c_idx == 0) ? dec->cur_pic->y : ((c_idx == 1) ? dec->cur_pic->u : dec->cur_pic->v);
    int stride = (c_idx == 0) ? dec->cur_pic->stride_y : dec->cur_pic->stride_c;
    hevc_idct_add(plane + y0 * stride + x0, stride, coeffs, log2_sz,
                  (is_intra && c_idx == 0 && log2_sz == 2), tx_skip, bd);
}

/* Mark vertical & horizontal DBF edges on the 4x4 grid */
static void mark_edges(struct hevc_dec *dec, int x0, int y0, int w, int h, uint8_t bits) {
    int pw = dec->sps.min_pu_w;
    int x4 = x0 >> 2, y4 = y0 >> 2, w4 = w >> 2, h4 = h >> 2;
    if (x0 > 0) {
        for (int dy = 0; dy < h4; dy++) dec->edge_v[(y4 + dy) * pw + x4] |= bits;
    }
    if (y0 > 0) {
        for (int dx = 0; dx < w4; dx++) dec->edge_h[y4 * pw + (x4 + dx)] |= bits;
    }
}

/* ==== §7.3.8.8 Transform Tree & Transform Unit ==== */
static void decode_transform_tree(struct hevc_dec *dec, int x0, int y0, int xBase, int yBase,
                                  int log2_sz, int depth, int blk_idx,
                                  int is_intra, int intra_y_mode, int intra_c_mode,
                                  int part_mode, int cbf_cb_parent, int cbf_cr_parent) {
    struct hevc_cabac *c = &dec->cabac;
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_pps *pps = &dec->pps;
    int n = 1 << log2_sz;

    int intra_split = (is_intra && part_mode == HEVC_PART_NxN) ? 1 : 0;
    int max_depth   = is_intra ? sps->max_tx_depth_intra : sps->max_tx_depth_inter;
    int inter_split = (!is_intra && max_depth == 0 && part_mode != HEVC_PART_2Nx2N && depth == 0) ? 1 : 0;

    int split = 0;
    if (log2_sz <= sps->log2_max_tb_size && log2_sz > sps->log2_min_tb_size &&
        depth < max_depth && !(intra_split && depth == 0)) {
        split = hevc_cabac_decode_bin(c, CTX_SPLIT_TX + (5 - log2_sz));
    } else if (log2_sz > sps->log2_max_tb_size || (intra_split && depth == 0) || inter_split) {
        split = 1;
    }

    int cbf_cb = cbf_cb_parent;
    int cbf_cr = cbf_cr_parent;
    if (log2_sz > 2) {
        if (depth == 0 || cbf_cb_parent) {
            cbf_cb = hevc_cabac_decode_bin(c, CTX_CBF_CHROMA + depth);
        }
        if (depth == 0 || cbf_cr_parent) {
            cbf_cr = hevc_cabac_decode_bin(c, CTX_CBF_CHROMA + depth);
        }
    }

    if (split) {
        int h = n >> 1;
        decode_transform_tree(dec, x0,     y0,     x0, y0, log2_sz - 1, depth + 1, 0,
                              is_intra, intra_y_mode, intra_c_mode, part_mode, cbf_cb, cbf_cr);
        decode_transform_tree(dec, x0 + h, y0,     x0, y0, log2_sz - 1, depth + 1, 1,
                              is_intra, intra_y_mode, intra_c_mode, part_mode, cbf_cb, cbf_cr);
        decode_transform_tree(dec, x0,     y0 + h, x0, y0, log2_sz - 1, depth + 1, 2,
                              is_intra, intra_y_mode, intra_c_mode, part_mode, cbf_cb, cbf_cr);
        decode_transform_tree(dec, x0 + h, y0 + h, x0, y0, log2_sz - 1, depth + 1, 3,
                              is_intra, intra_y_mode, intra_c_mode, part_mode, cbf_cb, cbf_cr);
        return;
    }

    /* Leaf Transform Unit */
    int cbf_luma = 1;
    if (is_intra || depth != 0 || cbf_cb || cbf_cr) {
        cbf_luma = hevc_cabac_decode_bin(c, CTX_CBF_LUMA + (depth == 0 ? 1 : 0));
    }

    /* For INTRA: predict luma (and chroma if leaf >= 8 or blk_idx == 3) BEFORE residual add! */
    int ly_mode = is_intra ? (int)dec->intra_y[(y0 >> 2) * sps->min_pu_w + (x0 >> 2)] : 0;
    if (is_intra) {
        if (dec->pipe) {
            pipe_emit_cmd(dec, RCMD_INTRA_Y, 0, (uint8_t)log2_sz, (uint8_t)ly_mode, x0, y0, 0, 0, 0);
            if (log2_sz > 2) {
                pipe_emit_cmd(dec, RCMD_INTRA_C, 1, (uint8_t)(log2_sz - 1), (uint8_t)intra_c_mode, x0 >> 1, y0 >> 1, 0, 0, 0);
                pipe_emit_cmd(dec, RCMD_INTRA_C, 2, (uint8_t)(log2_sz - 1), (uint8_t)intra_c_mode, x0 >> 1, y0 >> 1, 0, 0, 0);
            } else if (blk_idx == 3) {
                pipe_emit_cmd(dec, RCMD_INTRA_C, 1, 2, (uint8_t)intra_c_mode, xBase >> 1, yBase >> 1, 0, 0, 0);
                pipe_emit_cmd(dec, RCMD_INTRA_C, 2, 2, (uint8_t)intra_c_mode, xBase >> 1, yBase >> 1, 0, 0, 0);
            }
        } else {
            hevc_intra_pred_luma(dec, x0, y0, log2_sz, ly_mode);
            if (log2_sz > 2) {
                hevc_intra_pred_chroma(dec, 1, x0 >> 1, y0 >> 1, log2_sz - 1, intra_c_mode);
                hevc_intra_pred_chroma(dec, 2, x0 >> 1, y0 >> 1, log2_sz - 1, intra_c_mode);
            } else if (blk_idx == 3) {
                hevc_intra_pred_chroma(dec, 1, xBase >> 1, yBase >> 1, 2, intra_c_mode);
                hevc_intra_pred_chroma(dec, 2, xBase >> 1, yBase >> 1, 2, intra_c_mode);
            }
        }
    }

    int has_chroma_tu = (log2_sz > 2) || (blk_idx == 3);
    int do_cb = has_chroma_tu && cbf_cb;
    int do_cr = has_chroma_tu && cbf_cr;

    /* §7.3.8.10: cbfChroma = cbf_cb || cbf_cr regardless of blk_idx (triggers cu_qp_delta at blk_idx=0!) */
    if (cbf_luma || cbf_cb || cbf_cr) {
        if (pps->cu_qp_delta_enabled && !dec->cu_qp_delta_coded) {
            decode_cu_qp_delta(dec);
        }
    }

    /* Mark TU boundaries & cbf_y for DBF! */
    mark_edges(dec, x0, y0, n, n, 3U); /* bit 0 = edge, bit 1 = TU edge */
    if (cbf_luma) {
        int pw = sps->min_pu_w;
        int x4 = x0 >> 2, y4 = y0 >> 2, n4 = n >> 2;
        for (int dy = 0; dy < n4; dy++)
            for (int dx = 0; dx < n4; dx++)
                dec->cbf_y[(y4 + dy) * pw + (x4 + dx)] = 1U;
        decode_residual_and_add(dec, x0, y0, log2_sz, 0, is_intra, ly_mode);
    }
    if (do_cb) {
        int cx = (log2_sz > 2) ? (x0 >> 1) : (xBase >> 1);
        int cy = (log2_sz > 2) ? (y0 >> 1) : (yBase >> 1);
        int cl2 = (log2_sz > 2) ? (log2_sz - 1) : 2;
        decode_residual_and_add(dec, cx, cy, cl2, 1, is_intra, intra_c_mode);
    }
    if (do_cr) {
        int cx = (log2_sz > 2) ? (x0 >> 1) : (xBase >> 1);
        int cy = (log2_sz > 2) ? (y0 >> 1) : (yBase >> 1);
        int cl2 = (log2_sz > 2) ? (log2_sz - 1) : 2;
        decode_residual_and_add(dec, cx, cy, cl2, 2, is_intra, intra_c_mode);
    }

    /* Mark 4x4 TU samples as reconstructed for exact sibling intra availability! */
    if (is_intra) {
        if (dec->pipe) pipe_emit_cmd(dec, RCMD_MARK_AVAIL, 0, 0, 0, x0, y0, n, n, 0);
        else           mark_tu_avail_serial(dec, x0, y0, n, n);
    }
}

/* ==== §8.4.2 Intra Luma MPM3 Derivation ==== */
static void derive_luma_mpm(const struct hevc_dec *dec, int xPb, int yPb, int mpm[3]) {
    const struct hevc_sps *sps = &dec->sps;
    int pw = sps->min_pu_w;
    int cb_sh = sps->log2_min_cb_size, cb_w = sps->min_cb_w;

    int candA = 1, candB = 1; /* default DC */
    if (xPb > 0) {
        int cb_x = (xPb - 1) >> cb_sh, cb_y = yPb >> cb_sh;
        if (dec->cu_avail[cb_y * cb_w + cb_x]) {
            const struct hevc_mvf *m = &dec->mvf[(yPb >> 2) * pw + ((xPb - 1) >> 2)];
            if (m->is_intra) candA = (int)dec->intra_y[(yPb >> 2) * pw + ((xPb - 1) >> 2)];
        }
    }
    /* CRITICAL ITU-T H.265 §8.4.2 rule: candB is DC if yPb is on top edge of a CTB! */
    if (yPb > 0 && ((yPb - 1) >> sps->log2_ctb_size) == (yPb >> sps->log2_ctb_size)) {
        int cb_x = xPb >> cb_sh, cb_y = (yPb - 1) >> cb_sh;
        if (dec->cu_avail[cb_y * cb_w + cb_x]) {
            const struct hevc_mvf *m = &dec->mvf[((yPb - 1) >> 2) * pw + (xPb >> 2)];
            if (m->is_intra) candB = (int)dec->intra_y[((yPb - 1) >> 2) * pw + (xPb >> 2)];
        }
    }

    if (candA == candB) {
        if (candA < 2) {
            mpm[0] = 0; mpm[1] = 1; mpm[2] = 26;
        } else {
            mpm[0] = candA;
            mpm[1] = 2 + ((candA + 29) % 32);
            mpm[2] = 2 + ((candA - 1) % 32);
        }
    } else {
        mpm[0] = candA;
        mpm[1] = candB;
        if (candA != 0 && candB != 0) mpm[2] = 0;
        else                          mpm[2] = (candA + candB < 2) ? 26 : 1;
    }
}

/* ==== §7.3.8.6 Prediction Unit (returns merge_flag) ==== */
static int decode_pu(struct hevc_dec *dec, int xCb, int yCb, int nCbS,
                     int xPb, int yPb, int nPbW, int nPbH, int part_idx, int cu_skip) {
    struct hevc_cabac *c = &dec->cabac;
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_slice_hdr *sh = &dec->sh;
    struct hevc_mvf mvf;
    hevc_memzero(&mvf, sizeof(mvf));

    int merge_flag = cu_skip ? 1 : hevc_cabac_decode_bin(c, CTX_MERGE_FLAG);
    if (merge_flag) {
        int merge_idx = 0;
        if (sh->max_num_merge_cand > 1) {
            if (hevc_cabac_decode_bin(c, CTX_MERGE_IDX)) {
                merge_idx = 1;
                while (merge_idx < sh->max_num_merge_cand - 1 && hevc_cabac_decode_bypass(c)) {
                    merge_idx++;
                }
            }
        }
        hevc_derive_merge_mv(dec, xCb, yCb, nCbS, xPb, yPb, nPbW, nPbH, part_idx, merge_idx, &mvf);
    } else {
        int pred_idc = 0; /* 0=L0, 1=L1, 2=BI */
        if (sh->slice_type == HEVC_SLICE_B) {
            if (nPbW + nPbH != 12) {
                int ct_d = (int)dec->ct_depth[(yCb >> sps->log2_min_cb_size) * sps->min_cb_w + (xCb >> sps->log2_min_cb_size)];
                if (hevc_cabac_decode_bin(c, CTX_INTER_PRED_IDC + ct_d)) {
                    pred_idc = 2; /* BI */
                } else {
                    pred_idc = hevc_cabac_decode_bin(c, CTX_INTER_PRED_IDC + 4);
                }
            } else {
                pred_idc = hevc_cabac_decode_bin(c, CTX_INTER_PRED_IDC + 4);
            }
        }
        mvf.ref_idx[0] = -1;
        mvf.ref_idx[1] = -1;
        mvf.pred_flag  = (pred_idc == 0) ? 1U : ((pred_idc == 1) ? 2U : 3U);

        if (mvf.pred_flag & 1U) {
            int ridx = 0;
            if (sh->num_ref_idx_l0_active > 1) {
                int lim = sh->num_ref_idx_l0_active - 1;
                while (ridx < lim) {
                    int bin = (ridx < 2) ? hevc_cabac_decode_bin(c, CTX_REF_IDX + ridx)
                                         : hevc_cabac_decode_bypass(c);
                    if (!bin) break;
                    ridx++;
                }
            }
            struct hevc_mv mvd, mvp;
            decode_mvd(c, &mvd);
            int mvp_flag = hevc_cabac_decode_bin(c, CTX_MVP_FLAG);
            hevc_derive_amvp_mv(dec, xPb, yPb, nPbW, nPbH, 0, ridx, mvp_flag, &mvp);
            mvf.ref_idx[0] = (int8_t)ridx;
            mvf.mv[0].x    = (int16_t)(mvp.x + mvd.x);
            mvf.mv[0].y    = (int16_t)(mvp.y + mvd.y);
        }
        if (mvf.pred_flag & 2U) {
            int ridx = 0;
            if (sh->num_ref_idx_l1_active > 1) {
                int lim = sh->num_ref_idx_l1_active - 1;
                while (ridx < lim) {
                    int bin = (ridx < 2) ? hevc_cabac_decode_bin(c, CTX_REF_IDX + ridx)
                                         : hevc_cabac_decode_bypass(c);
                    if (!bin) break;
                    ridx++;
                }
            }
            struct hevc_mv mvd = {0, 0}, mvp;
            if (!(sh->mvd_l1_zero_flag && pred_idc == 2)) {
                decode_mvd(c, &mvd);
            }
            int mvp_flag = hevc_cabac_decode_bin(c, CTX_MVP_FLAG);
            hevc_derive_amvp_mv(dec, xPb, yPb, nPbW, nPbH, 1, ridx, mvp_flag, &mvp);
            mvf.ref_idx[1] = (int8_t)ridx;
            mvf.mv[1].x    = (int16_t)(mvp.x + mvd.x);
            mvf.mv[1].y    = (int16_t)(mvp.y + mvd.y);
        }
    }

    /* Populate 4x4 MVF grid + mark 4x4 PU available (edge_v bit 3) + PU boundary for DBF + MC */
    int pw = sps->min_pu_w;
    int x4 = xPb >> 2, y4 = yPb >> 2, w4 = nPbW >> 2, h4 = nPbH >> 2;
    for (int dy = 0; dy < h4; dy++) {
        for (int dx = 0; dx < w4; dx++) {
            int idx = (y4 + dy) * pw + (x4 + dx);
            dec->mvf[idx] = mvf;
            dec->edge_v[idx] |= 8U;
        }
    }

    mark_edges(dec, xPb, yPb, nPbW, nPbH, 1U);
    if (dec->pipe) pipe_emit_inter(dec, xPb, yPb, nPbW, nPbH, &mvf);
    else           hevc_inter_pred_pu(dec, xPb, yPb, nPbW, nPbH, &mvf);
    return merge_flag;
}

/* ==== §7.3.8.5 Coding Unit ==== */
static void decode_coding_unit(struct hevc_dec *dec, int x0, int y0, int log2_sz, int depth) {
    struct hevc_cabac *c = &dec->cabac;
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_pps *pps = &dec->pps;
    const struct hevc_slice_hdr *sh = &dec->sh;
    int n = 1 << log2_sz;
    int cb_sh = sps->log2_min_cb_size;
    int cb_w  = sps->min_cb_w;
    int ncb   = n >> cb_sh;

    /* Fill ct_depth on min_cb grid */
    for (int dy = 0; dy < ncb; dy++)
        for (int dx = 0; dx < ncb; dx++)
            dec->ct_depth[((y0 >> cb_sh) + dy) * cb_w + ((x0 >> cb_sh) + dx)] = (uint8_t)depth;

    /* cu_skip_flag (P/B slices only, Table 9-44) */
    int cu_skip = 0;
    if (sh->slice_type != HEVC_SLICE_I) {
        int ctx_inc = 0;
        if (x0 > 0 && dec->cu_avail[(y0 >> cb_sh) * cb_w + ((x0 - 1) >> cb_sh)]) {
            /* Reuse cu_avail bit 1 to store cu_skip_flag! */
            if (dec->cu_avail[(y0 >> cb_sh) * cb_w + ((x0 - 1) >> cb_sh)] & 2U) ctx_inc++;
        }
        if (y0 > 0 && dec->cu_avail[((y0 - 1) >> cb_sh) * cb_w + (x0 >> cb_sh)]) {
            if (dec->cu_avail[((y0 - 1) >> cb_sh) * cb_w + (x0 >> cb_sh)] & 2U) ctx_inc++;
        }
        cu_skip = hevc_cabac_decode_bin(c, CTX_CU_SKIP + ctx_inc);
    }

    if (cu_skip) {
        (void)decode_pu(dec, x0, y0, n, x0, y0, n, n, 0, 1);
        mark_edges(dec, x0, y0, n, n, 3U); /* Every CU boundary is also a TU boundary (§8.7.2.4)! */
        /* Mark CU available (+ bit 1 = cu_skip), 4x4 reconstructed (edge_v bit 2), & record QP */
        int qp_set = dec->cu_qp_delta_coded ? dec->cur_qp_y : derive_qp_y_pred(dec);
        for (int dy = 0; dy < ncb; dy++) {
            for (int dx = 0; dx < ncb; dx++) {
                int idx = ((y0 >> cb_sh) + dy) * cb_w + ((x0 >> cb_sh) + dx);
                dec->cu_avail[idx] = 3U; /* bit0=avail, bit1=skip */
                dec->qp_y_tab[idx] = (uint8_t)qp_set;
            }
        }
        if (dec->pipe) pipe_emit_cmd(dec, RCMD_MARK_AVAIL, 0, 0, 0, x0, y0, n, n, 0);
        else           mark_tu_avail_serial(dec, x0, y0, n, n);
        return;
    }

    int is_intra = 1;
    if (sh->slice_type != HEVC_SLICE_I) {
        is_intra = hevc_cabac_decode_bin(c, CTX_PRED_MODE);
    }

    /* part_mode binarization (Table 9-38 & Table 9-43) */
    int part_mode = HEVC_PART_2Nx2N;
    if (is_intra) {
        if (log2_sz == sps->log2_min_cb_size) {
            int b0 = hevc_cabac_decode_bin(c, CTX_PART_MODE + 0);
            part_mode = b0 ? HEVC_PART_2Nx2N : HEVC_PART_NxN;
        }
    } else {
        int b0 = hevc_cabac_decode_bin(c, CTX_PART_MODE + 0);
        if (b0) {
            part_mode = HEVC_PART_2Nx2N;
        } else {
            int b1 = hevc_cabac_decode_bin(c, CTX_PART_MODE + 1);
            if (log2_sz == sps->log2_min_cb_size) {
                if (b1) {
                    part_mode = HEVC_PART_2NxN;
                } else if (log2_sz == 3) {
                    part_mode = HEVC_PART_Nx2N; /* NxN forbidden for 8x8 inter! */
                } else {
                    int b2 = hevc_cabac_decode_bin(c, CTX_PART_MODE + 2);
                    part_mode = b2 ? HEVC_PART_Nx2N : HEVC_PART_NxN;
                }
            } else if (!sps->amp_enabled) {
                part_mode = b1 ? HEVC_PART_2NxN : HEVC_PART_Nx2N;
            } else {
                /* AMP enabled and log2_sz > min_cb_size (ctxInc 3 for bin2, bypass for bin3!) */
                int b2 = hevc_cabac_decode_bin(c, CTX_PART_MODE + 3);
                if (b1) {
                    if (b2) part_mode = HEVC_PART_2NxN;
                    else    part_mode = hevc_cabac_decode_bypass(c) ? HEVC_PART_2NxnD : HEVC_PART_2NxnU;
                } else {
                    if (b2) part_mode = HEVC_PART_Nx2N;
                    else    part_mode = hevc_cabac_decode_bypass(c) ? HEVC_PART_nRx2N : HEVC_PART_nLx2N;
                }
            }
        }
    }

    if (is_intra) {
        /* Mark 4x4 MVF grid as INTRA & CU available before decoding sub-TUs */
        int pw = sps->min_pu_w;
        int x4 = x0 >> 2, y4 = y0 >> 2, n4 = n >> 2;
        struct hevc_mvf imvf;
        hevc_memzero(&imvf, sizeof(imvf));
        imvf.ref_idx[0] = -1; imvf.ref_idx[1] = -1; imvf.is_intra = 1U;
        for (int dy = 0; dy < n4; dy++) {
            for (int dx = 0; dx < n4; dx++) {
                int idx = (y4 + dy) * pw + (x4 + dx);
                dec->mvf[idx] = imvf;
                dec->edge_v[idx] |= 8U;
            }
        }

        int pb_off = (part_mode == HEVC_PART_NxN) ? (n >> 1) : n;
        int n_pb   = (part_mode == HEVC_PART_NxN) ? 2 : 1;
        uint8_t prev_f[4];
        for (int j = 0; j < n_pb; j++)
            for (int i = 0; i < n_pb; i++)
                prev_f[j * 2 + i] = (uint8_t)hevc_cabac_decode_bin(c, CTX_PREV_INTRA_LUMA);

        int luma_modes[4] = {0, 0, 0, 0};
        for (int j = 0; j < n_pb; j++) {
            for (int i = 0; i < n_pb; i++) {
                int xp = x0 + i * pb_off, yp = y0 + j * pb_off;
                int mpm[3];
                derive_luma_mpm(dec, xp, yp, mpm);
                int mode;
                if (prev_f[j * 2 + i]) {
                    int m_idx = 0;
                    if (hevc_cabac_decode_bypass(c)) {
                        m_idx = hevc_cabac_decode_bypass(c) ? 2 : 1;
                    }
                    mode = mpm[m_idx];
                } else {
                    /* Sort mpm[0..2] ascending */
                    int s0 = mpm[0], s1 = mpm[1], s2 = mpm[2], t;
                    if (s0 > s1) { t = s0; s0 = s1; s1 = t; }
                    if (s0 > s2) { t = s0; s0 = s2; s2 = t; }
                    if (s1 > s2) { t = s1; s1 = s2; s2 = t; }
                    int rem = (int)hevc_cabac_decode_bypass_bins(c, 5);
                    if (rem >= s0) rem++;
                    if (rem >= s1) rem++;
                    if (rem >= s2) rem++;
                    mode = rem;
                }
                luma_modes[j * 2 + i] = mode;
                int p4 = pb_off >> 2;
                for (int dy = 0; dy < p4; dy++)
                    for (int dx = 0; dx < p4; dx++)
                        dec->intra_y[((yp >> 2) + dy) * pw + ((xp >> 2) + dx)] = (uint8_t)mode;
                /* Mark sub-PU availability as we decode? Wait: intra_y uses cu_avail per min_cb (8x8),
                 * and for 8x8 NxN (4x4 PUs), MPM for sub-block 1/2/3 reads dec->intra_y of sub-block 0/1/2
                 * which share the SAME 8x8 min_cb -> set cu_avail = 1 NOW before loop! */
                dec->cu_avail[(yp >> cb_sh) * cb_w + (xp >> cb_sh)] = 1U;
            }
        }
        /* Ensure full CU marked available for intra reference sample lookup of sibling TUs */
        for (int dy = 0; dy < ncb; dy++)
            for (int dx = 0; dx < ncb; dx++)
                dec->cu_avail[((y0 >> cb_sh) + dy) * cb_w + ((x0 >> cb_sh) + dx)] = 1U;

        /* intra_chroma_pred_mode (Table 8-2) */
        int c_mode;
        if (!hevc_cabac_decode_bin(c, CTX_INTRA_CHROMA)) {
            c_mode = luma_modes[0]; /* DM */
        } else {
            static const uint8_t cm_base[4] = { 0, 26, 10, 1 };
            uint32_t idx = hevc_cabac_decode_bypass_bins(c, 2);
            c_mode = (cm_base[idx] == (uint8_t)luma_modes[0]) ? 34 : (int)cm_base[idx];
        }

        mark_edges(dec, x0, y0, n, n, 1U);
        decode_transform_tree(dec, x0, y0, x0, y0, log2_sz, 0, 0,
                              1, luma_modes[0], c_mode, part_mode, 0, 0);
    } else {
        /* INTER CU */
        int h = n >> 1, q = n >> 2;
        int pu0_merge = 0;
        switch (part_mode) {
            case HEVC_PART_2Nx2N:
                pu0_merge = decode_pu(dec, x0, y0, n, x0, y0, n, n, 0, 0);
                break;
            case HEVC_PART_2NxN:
                (void)decode_pu(dec, x0, y0, n, x0, y0,     n, h, 0, 0);
                (void)decode_pu(dec, x0, y0, n, x0, y0 + h, n, h, 1, 0);
                break;
            case HEVC_PART_Nx2N:
                (void)decode_pu(dec, x0, y0, n, x0,     y0, h, n, 0, 0);
                (void)decode_pu(dec, x0, y0, n, x0 + h, y0, h, n, 1, 0);
                break;
            case HEVC_PART_NxN:
                (void)decode_pu(dec, x0, y0, n, x0,     y0,     h, h, 0, 0);
                (void)decode_pu(dec, x0, y0, n, x0 + h, y0,     h, h, 1, 0);
                (void)decode_pu(dec, x0, y0, n, x0,     y0 + h, h, h, 2, 0);
                (void)decode_pu(dec, x0, y0, n, x0 + h, y0 + h, h, h, 3, 0);
                break;
            case HEVC_PART_2NxnU:
                (void)decode_pu(dec, x0, y0, n, x0, y0,     n, q,     0, 0);
                (void)decode_pu(dec, x0, y0, n, x0, y0 + q, n, n - q, 1, 0);
                break;
            case HEVC_PART_2NxnD:
                (void)decode_pu(dec, x0, y0, n, x0, y0,         n, n - q, 0, 0);
                (void)decode_pu(dec, x0, y0, n, x0, y0 + n - q, n, q,     1, 0);
                break;
            case HEVC_PART_nLx2N:
                (void)decode_pu(dec, x0, y0, n, x0,     y0, q,     n, 0, 0);
                (void)decode_pu(dec, x0, y0, n, x0 + q, y0, n - q, n, 1, 0);
                break;
            case HEVC_PART_nRx2N:
                (void)decode_pu(dec, x0, y0, n, x0,         y0, n - q, n, 0, 0);
                (void)decode_pu(dec, x0, y0, n, x0 + n - q, y0, q,     n, 1, 0);
                break;
        }

        mark_edges(dec, x0, y0, n, n, 3U); /* Every CU boundary is also a TU boundary (§8.7.2.4)! */
        /* §7.3.8.5: rqt_root_cbf is inferred 1 when part_mode==2Nx2N && merge_flag==1! */
        int rqt_root_cbf = 1;
        if (!(part_mode == HEVC_PART_2Nx2N && pu0_merge)) {
            rqt_root_cbf = hevc_cabac_decode_bin(c, CTX_RQT_ROOT_CBF);
        }
        if (rqt_root_cbf) {
            decode_transform_tree(dec, x0, y0, x0, y0, log2_sz, 0, 0,
                                  0, 0, 0, part_mode, 0, 0);
        }

        for (int dy = 0; dy < ncb; dy++)
            for (int dx = 0; dx < ncb; dx++)
                dec->cu_avail[((y0 >> cb_sh) + dy) * cb_w + ((x0 >> cb_sh) + dx)] = 1U;
        if (dec->pipe) pipe_emit_cmd(dec, RCMD_MARK_AVAIL, 0, 0, 0, x0, y0, n, n, 0);
        else           mark_tu_avail_serial(dec, x0, y0, n, n);
    }

    /* Record final QP on min_cb grid for DBF & future QGs */
    int qp_set = dec->cu_qp_delta_coded ? dec->cur_qp_y : derive_qp_y_pred(dec);
    for (int dy = 0; dy < ncb; dy++)
        for (int dx = 0; dx < ncb; dx++)
            dec->qp_y_tab[((y0 >> cb_sh) + dy) * cb_w + ((x0 >> cb_sh) + dx)] = (uint8_t)qp_set;
    (void)pps;
}

/* ==== §7.3.8.4 Coding Quadtree ==== */
static void decode_coding_quadtree(struct hevc_dec *dec, int x0, int y0, int log2_sz, int depth) {
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_pps *pps = &dec->pps;
    int n = 1 << log2_sz;

    /* Reset Quantization Group if entering a new QG */
    if (pps->cu_qp_delta_enabled && log2_sz >= pps->log2_min_cu_qp_delta_size) {
        dec->cu_qp_delta_coded = 0;
        dec->qg_x = x0;
        dec->qg_y = y0;
    }

    int split = 0;
    if (x0 + n <= sps->width && y0 + n <= sps->height && log2_sz > sps->log2_min_cb_size) {
        /* Table 9-44: split_cu_flag ctxInc = (depthL > depth) + (depthA > depth) */
        int cb_sh = sps->log2_min_cb_size, cb_w = sps->min_cb_w;
        int ctx_inc = 0;
        if (x0 > 0 && dec->cu_avail[(y0 >> cb_sh) * cb_w + ((x0 - 1) >> cb_sh)]) {
            if ((int)dec->ct_depth[(y0 >> cb_sh) * cb_w + ((x0 - 1) >> cb_sh)] > depth) ctx_inc++;
        }
        if (y0 > 0 && dec->cu_avail[((y0 - 1) >> cb_sh) * cb_w + (x0 >> cb_sh)]) {
            if ((int)dec->ct_depth[((y0 - 1) >> cb_sh) * cb_w + (x0 >> cb_sh)] > depth) ctx_inc++;
        }
        split = hevc_cabac_decode_bin(&dec->cabac, CTX_SPLIT_CU + ctx_inc);
    } else if (log2_sz > sps->log2_min_cb_size) {
        /* Forced split across picture bottom/right boundary */
        split = 1;
    }

    if (split) {
        int h = n >> 1;
        decode_coding_quadtree(dec, x0,     y0,     log2_sz - 1, depth + 1);
        if (x0 + h < sps->width)
            decode_coding_quadtree(dec, x0 + h, y0,     log2_sz - 1, depth + 1);
        if (y0 + h < sps->height)
            decode_coding_quadtree(dec, x0,     y0 + h, log2_sz - 1, depth + 1);
        if (x0 + h < sps->width && y0 + h < sps->height)
            decode_coding_quadtree(dec, x0 + h, y0 + h, log2_sz - 1, depth + 1);
    } else {
        decode_coding_unit(dec, x0, y0, log2_sz, depth);
    }
}

/* ==== §7.3.8.1 Slice Segment Data CTU Raster Loop ==== */
int hevc_decode_slice_data(struct hevc_dec *dec) {
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_slice_hdr *sh = &dec->sh;

    if (sh->first_slice_in_pic) {
        size_t min_pu = (size_t)sps->min_pu_w * (size_t)sps->min_pu_h;
        size_t min_cb = (size_t)sps->min_cb_w * (size_t)sps->min_cb_h;
        hevc_memzero64(dec->mvf,        min_pu * sizeof(struct hevc_mvf));
        hevc_memzero64(dec->cu_avail,   min_cb);
        hevc_memzero64(dec->ct_depth,   min_cb);
        hevc_memzero64(dec->cbf_y,      min_pu);
        hevc_memzero64(dec->edge_v,     min_pu);
        hevc_memzero64(dec->edge_h,     min_pu);
        hevc_memzero64(dec->tu_avail_y, min_pu);
        hevc_memzero64(dec->tu_avail_c, min_pu);
    }

    dec->cur_qp_y = sh->slice_qp_y;
    dec->cu_qp_delta_coded = 0;

    int total_ctbs = sps->ctb_w * sps->ctb_h;
    int addr = sh->slice_segment_addr;
    struct hevc_pipe *pp = dec->pipe;

    while (addr < total_ctbs) {
        int rx = addr % sps->ctb_w;
        int ry = addr / sps->ctb_w;

        if (pp && rx == 0) {
            while (!__atomic_load_n(&pp->abort_flag, __ATOMIC_ACQUIRE)) {
                int32_t ry_y = __atomic_load_n(&pp->recon_y_done, __ATOMIC_ACQUIRE);
                int32_t ry_c = __atomic_load_n(&pp->recon_c_done, __ATOMIC_ACQUIRE);
                int32_t min_r = (ry_y < ry_c) ? ry_y : ry_c;
                if (ry - min_r < HEVC_PIPE_SLOTS) break;
                hevc_spin_yield();
            }
            struct hevc_pipe_row *row = &pp->rows[ry & (HEVC_PIPE_SLOTS - 1)];
            row->num_cmds = 0U;
            row->num_mvfs = 0U;
            row->num_nz   = 0U;
            pp->cur_ry    = ry;
        }

        if (sps->sao_enabled && (sh->sao_luma_flag || sh->sao_chroma_flag)) {
            decode_sao_ctu(dec, rx, ry);
        }
        decode_coding_quadtree(dec, rx << sps->log2_ctb_size, ry << sps->log2_ctb_size,
                               sps->log2_ctb_size, 0);

        int end_of_slice = hevc_cabac_decode_terminate(&dec->cabac);
        addr++;
        if (pp && (rx == sps->ctb_w - 1 || end_of_slice || addr == total_ctbs)) {
            __atomic_store_n(&pp->cabac_row_done, ry + 1, __ATOMIC_RELEASE);
        }
        if (end_of_slice) break;
    }
    if (pp) {
        __atomic_store_n(&pp->cabac_row_done, sps->ctb_h, __ATOMIC_RELEASE);
    }
    return 0;
}

/* ==== Stage 2Y (Thread B0): Luma Intra + Luma Inter MC + Luma IDCT ==== */
void hevc_pipe_run_recon_y(struct hevc_dec *dec) {
    struct hevc_pipe *pp = dec->pipe;
    const struct hevc_sps *sps = &dec->sps;
    int ctb_h = sps->ctb_h;
    int pw = sps->min_pu_w;
    int sy = dec->cur_pic->stride_y;
    uint16_t *py = dec->cur_pic->y;
    int16_t *coeffs = dec->coeff_buf;

    for (int ry = 0; ry < ctb_h; ry++) {
        while (__atomic_load_n(&pp->cabac_row_done, __ATOMIC_ACQUIRE) <= ry) {
            if (__atomic_load_n(&pp->abort_flag, __ATOMIC_ACQUIRE)) return;
            hevc_spin_yield();
        }
        const struct hevc_pipe_row *row = &pp->rows[ry & (HEVC_PIPE_SLOTS - 1)];
        uint32_t nc = row->num_cmds;
        const struct hevc_rcmd *cmds = row->cmds;
        const struct hevc_mvf  *mvfs = row->mvfs;
        const struct hevc_nz_entry *nz = row->nz;

        for (uint32_t i = 0; i < nc; i++) {
            const struct hevc_rcmd *cm = &cmds[i];
            if (cm->kind == RCMD_INTRA_Y) {
                hevc_intra_pred_luma(dec, cm->x, cm->y, cm->log2_sz, cm->param);
            } else if (cm->kind == RCMD_INTER) {
                hevc_inter_pred_luma(dec, cm->x, cm->y, cm->w, cm->h, &mvfs[cm->aux]);
            } else if (cm->kind == RCMD_IDCT && cm->c_idx == 0U) {
                int l2 = (int)cm->log2_sz;
                int n2 = 1 << (l2 + l2);
                if (n2 >= 32) {
                    hevc_memzero64(coeffs, (size_t)n2 * sizeof(int16_t));
                } else {
                    uint64_t *q = (uint64_t *)coeffs;
                    q[0] = 0ULL; q[1] = 0ULL; q[2] = 0ULL; q[3] = 0ULL;
                }
                const struct hevc_nz_entry *e = nz + cm->aux;
                int nnz = (int)cm->w;
                for (int k = 0; k < nnz; k++) coeffs[e[k].idx] = e[k].val;
                hevc_idct_add(py + (size_t)cm->y * (size_t)sy + cm->x, sy, coeffs, l2,
                              (cm->param & 1U) ? 1 : 0, (cm->param & 2U) ? 1 : 0,
                              (cm->param & 4U) ? 10 : 8);
            } else if (cm->kind == RCMD_MARK_AVAIL) {
                int x4 = cm->x >> 2, y4 = cm->y >> 2, w4 = cm->w >> 2, h4 = cm->h >> 2;
                for (int dy = 0; dy < h4; dy++) {
                    uint8_t *dst = dec->tu_avail_y + (y4 + dy) * pw + x4;
                    for (int dx = 0; dx < w4; dx++) dst[dx] = 1U;
                }
            }
        }
        __atomic_store_n(&pp->recon_y_done, ry + 1, __ATOMIC_RELEASE);
    }
}

/* ==== Stage 2C (Thread B2): Chroma U+V Intra + Inter MC + IDCT ==== */
void hevc_pipe_run_recon_c(struct hevc_dec *dec) {
    struct hevc_pipe *pp = dec->pipe;
    const struct hevc_sps *sps = &dec->sps;
    int ctb_h = sps->ctb_h;
    int pw = sps->min_pu_w;
    int sc = dec->cur_pic->stride_c;
    uint16_t *pu = dec->cur_pic->u;
    uint16_t *pv = dec->cur_pic->v;
    int16_t *coeffs = dec->coeff_buf_c;

    for (int ry = 0; ry < ctb_h; ry++) {
        while (__atomic_load_n(&pp->cabac_row_done, __ATOMIC_ACQUIRE) <= ry) {
            if (__atomic_load_n(&pp->abort_flag, __ATOMIC_ACQUIRE)) return;
            hevc_spin_yield();
        }
        const struct hevc_pipe_row *row = &pp->rows[ry & (HEVC_PIPE_SLOTS - 1)];
        uint32_t nc = row->num_cmds;
        const struct hevc_rcmd *cmds = row->cmds;
        const struct hevc_mvf  *mvfs = row->mvfs;
        const struct hevc_nz_entry *nz = row->nz;

        for (uint32_t i = 0; i < nc; i++) {
            const struct hevc_rcmd *cm = &cmds[i];
            if (cm->kind == RCMD_INTRA_C) {
                hevc_intra_pred_chroma(dec, cm->c_idx, cm->x, cm->y, cm->log2_sz, cm->param);
            } else if (cm->kind == RCMD_INTER) {
                hevc_inter_pred_chroma(dec, cm->x, cm->y, cm->w, cm->h, &mvfs[cm->aux]);
            } else if (cm->kind == RCMD_IDCT && cm->c_idx > 0U) {
                int l2 = (int)cm->log2_sz;
                int n2 = 1 << (l2 + l2);
                if (n2 >= 32) {
                    hevc_memzero64(coeffs, (size_t)n2 * sizeof(int16_t));
                } else {
                    uint64_t *q = (uint64_t *)coeffs;
                    q[0] = 0ULL; q[1] = 0ULL; q[2] = 0ULL; q[3] = 0ULL;
                }
                const struct hevc_nz_entry *e = nz + cm->aux;
                int nnz = (int)cm->w;
                for (int k = 0; k < nnz; k++) coeffs[e[k].idx] = e[k].val;
                uint16_t *pl = (cm->c_idx == 1U) ? pu : pv;
                hevc_idct_add(pl + (size_t)cm->y * (size_t)sc + cm->x, sc, coeffs, l2,
                              0, (cm->param & 2U) ? 1 : 0, (cm->param & 4U) ? 10 : 8);
            } else if (cm->kind == RCMD_MARK_AVAIL) {
                int x4 = cm->x >> 2, y4 = cm->y >> 2, w4 = cm->w >> 2, h4 = cm->h >> 2;
                for (int dy = 0; dy < h4; dy++) {
                    uint8_t *dst = dec->tu_avail_c + (y4 + dy) * pw + x4;
                    for (int dx = 0; dx < w4; dx++) dst[dx] = 1U;
                }
            }
        }
        __atomic_store_n(&pp->recon_c_done, ry + 1, __ATOMIC_RELEASE);
    }
}

/* ==== Stage 3 (Thread A2): Row-Lagged DBF-V + DBF-H + SAO + Border Pad ==== */
void hevc_pipe_run_filter(struct hevc_dec *dec) {
    struct hevc_pipe *pp = dec->pipe;
    const struct hevc_sps *sps = &dec->sps;
    const struct hevc_slice_hdr *sh = &dec->sh;
    int ctb_h = sps->ctb_h;
    int do_dbf = !sh->dbf_disabled;
    int do_sao = (sps->sao_enabled && (sh->sao_luma_flag || sh->sao_chroma_flag));

    for (int cy = 0; cy < ctb_h; cy++) {
        int need = (cy + 2 < ctb_h) ? (cy + 2) : ctb_h;
        while (!__atomic_load_n(&pp->abort_flag, __ATOMIC_ACQUIRE)) {
            int32_t ry_y = __atomic_load_n(&pp->recon_y_done, __ATOMIC_ACQUIRE);
            int32_t ry_c = __atomic_load_n(&pp->recon_c_done, __ATOMIC_ACQUIRE);
            if (ry_y >= need && ry_c >= need) break;
            hevc_spin_yield();
        }
        if (__atomic_load_n(&pp->abort_flag, __ATOMIC_ACQUIRE)) return;

        if (do_dbf) hevc_deblock_ctu_row(dec, cy);
        if (do_sao && cy >= 1) hevc_sao_ctu_row(dec, cy - 1);
    }
    if (do_sao && ctb_h > 0) {
        hevc_sao_ctu_row(dec, ctb_h - 1);
    }
    hevc_pad_pic_borders(dec->cur_pic, sps->width, sps->height);
    __atomic_store_n(&pp->filter_done, 1, __ATOMIC_RELEASE);
}
