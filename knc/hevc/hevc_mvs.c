/*
 * knc/hevc/hevc_mvs.c -- From-Scratch ITU-T H.265 §8.5.3.2 Spatial Merge & AMVP Derivation.
 * Zero libc, zero x87, zero scalar floats.
 */
#include "hevc.h"

static inline int clip3(int lo, int hi, int v) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

/* ITU-T H.265 §6.4.1 Block availability in Z-scan order (exact 4x4 PU order via edge_v bit 3!) */
static inline int zscan_avail(const struct hevc_dec *dec, int xCurr, int yCurr, int xNb, int yNb) {
    const struct hevc_sps *sps = &dec->sps;
    if (xNb < 0 || yNb < 0 || xNb >= sps->width || yNb >= sps->height) return 0;
    (void)xCurr; (void)yCurr;
    return (dec->edge_v[(yNb >> 2) * sps->min_pu_w + (xNb >> 2)] & 8U) ? 1 : 0;
}

static inline int same_mer_region(const struct hevc_dec *dec, int xA, int yA, int xB, int yB) {
    int sh = dec->pps.log2_parallel_merge_level;
    return ((xA >> sh) == (xB >> sh)) && ((yA >> sh) == (yB >> sh));
}

static inline int mvf_equal(const struct hevc_mvf *a, const struct hevc_mvf *b) {
    if (a->pred_flag != b->pred_flag) return 0;
    if (a->pred_flag & 1U) {
        if (a->ref_idx[0] != b->ref_idx[0] ||
            a->mv[0].x != b->mv[0].x || a->mv[0].y != b->mv[0].y) return 0;
    }
    if (a->pred_flag & 2U) {
        if (a->ref_idx[1] != b->ref_idx[1] ||
            a->mv[1].x != b->mv[1].x || a->mv[1].y != b->mv[1].y) return 0;
    }
    return 1;
}

static inline int get_nb_mvf(const struct hevc_dec *dec, int xCurr, int yCurr,
                             int xNb, int yNb, struct hevc_mvf *out) {
    if (!zscan_avail(dec, xCurr, yCurr, xNb, yNb)) return 0;
    const struct hevc_mvf *m = &dec->mvf[(yNb >> 2) * dec->sps.min_pu_w + (xNb >> 2)];
    if (m->is_intra || m->pred_flag == 0U) return 0;
    *out = *m;
    return 1;
}

/* §8.5.3.2.2 Derivation process for luma motion vectors for merge mode (spatial + combined + zero) */
void hevc_derive_merge_mv(struct hevc_dec *dec, int xCb, int yCb, int nCbS,
                          int xPb, int yPb, int nPbW, int nPbH, int part_idx,
                          int merge_idx, struct hevc_mvf *out_mvf) {
    const struct hevc_slice_hdr *sh = &dec->sh;
    int max_cand = sh->max_num_merge_cand;
    if (max_cand < 1) max_cand = 1;
    if (max_cand > 5) max_cand = 5;

    /* §8.5.3.2.1 singleMCLFlag: when log2ParallelMergeLevel > 2 and nCbS == 8, share CB origin */
    int xOrig = xPb, yOrig = yPb, wOrig = nPbW, hOrig = nPbH;
    int single_mcl = (dec->pps.log2_parallel_merge_level > 2 && nCbS == 8);
    if (single_mcl) {
        xOrig = xCb; yOrig = yCb; wOrig = nCbS; hOrig = nCbS; part_idx = 0;
    }

    /* Check if (xNb, yNb) belongs to 1st partition of same 2-part CU (excluded for part_idx == 1) */
    int is_2part_h = (!single_mcl && part_idx == 1 && nPbW == nCbS && nPbH < nCbS);
    int is_2part_v = (!single_mcl && part_idx == 1 && nPbH == nCbS && nPbW < nCbS);

    struct hevc_mvf cands[6];
    int ncand = 0;

    /* Spatial neighbor locations: A1, B1, B0, A0, B2 */
    int xA1 = xOrig - 1,         yA1 = yOrig + hOrig - 1;
    int xB1 = xOrig + wOrig - 1, yB1 = yOrig - 1;
    int xB0 = xOrig + wOrig,     yB0 = yOrig - 1;
    int xA0 = xOrig - 1,         yA0 = yOrig + hOrig;
    int xB2 = xOrig - 1,         yB2 = yOrig - 1;

    struct hevc_mvf mA1, mB1, mB0, mA0, mB2;
    int avA1 = 0, avB1 = 0, avB0 = 0, avA0 = 0, avB2 = 0;

    /* A1 */
    if (!same_mer_region(dec, xOrig, yOrig, xA1, yA1) && !is_2part_v) {
        avA1 = get_nb_mvf(dec, xOrig, yOrig, xA1, yA1, &mA1);
    }
    if (avA1) cands[ncand++] = mA1;

    /* B1 */
    if (!same_mer_region(dec, xOrig, yOrig, xB1, yB1) && !is_2part_h) {
        avB1 = get_nb_mvf(dec, xOrig, yOrig, xB1, yB1, &mB1);
    }
    if (avB1 && (!avA1 || !mvf_equal(&mB1, &mA1))) {
        cands[ncand++] = mB1;
    }

    /* B0 */
    if (!same_mer_region(dec, xOrig, yOrig, xB0, yB0)) {
        avB0 = get_nb_mvf(dec, xOrig, yOrig, xB0, yB0, &mB0);
    }
    if (avB0 && (!avB1 || !mvf_equal(&mB0, &mB1))) {
        cands[ncand++] = mB0;
    }

    /* A0 */
    if (!same_mer_region(dec, xOrig, yOrig, xA0, yA0)) {
        avA0 = get_nb_mvf(dec, xOrig, yOrig, xA0, yA0, &mA0);
    }
    if (avA0 && (!avA1 || !mvf_equal(&mA0, &mA1))) {
        cands[ncand++] = mA0;
    }

    /* B2 (only if fewer than 4 spatial candidates collected!) */
    if (ncand < 4 && !same_mer_region(dec, xOrig, yOrig, xB2, yB2)) {
        avB2 = get_nb_mvf(dec, xOrig, yOrig, xB2, yB2, &mB2);
        if (avB2 &&
            (!avA1 || !mvf_equal(&mB2, &mA1)) &&
            (!avB1 || !mvf_equal(&mB2, &mB1))) {
            cands[ncand++] = mB2;
        }
    }

    /* §8.5.3.2.4 Zero motion vector candidates (ref_idx = 0, 1, ..., numRef-1, then 0) */
    int num_ref = (sh->slice_type == HEVC_SLICE_B)
                      ? ((sh->num_ref_idx_l0_active < sh->num_ref_idx_l1_active)
                             ? sh->num_ref_idx_l0_active : sh->num_ref_idx_l1_active)
                      : sh->num_ref_idx_l0_active;
    int zero_idx = 0;
    while (ncand < max_cand) {
        struct hevc_mvf z;
        z.mv[0].x = 0; z.mv[0].y = 0;
        z.mv[1].x = 0; z.mv[1].y = 0;
        int r = (zero_idx < num_ref) ? zero_idx : 0;
        z.ref_idx[0] = (int8_t)r;
        z.ref_idx[1] = (sh->slice_type == HEVC_SLICE_B) ? (int8_t)r : (int8_t)-1;
        z.pred_flag  = (sh->slice_type == HEVC_SLICE_B) ? 3U : 1U;
        z.is_intra   = 0U;
        cands[ncand++] = z;
        zero_idx++;
    }

    if (merge_idx < 0) merge_idx = 0;
    if (merge_idx >= ncand) merge_idx = ncand - 1;
    *out_mvf = cands[merge_idx];
    out_mvf->is_intra = 0U;
}

/* §8.5.3.2.6 MV POC scaling */
static struct hevc_mv scale_mv(struct hevc_mv mv, int cur_poc, int nb_ref_poc, int cur_ref_poc) {
    int td = clip3(-128, 127, cur_poc - nb_ref_poc);
    int tb = clip3(-128, 127, cur_poc - cur_ref_poc);
    if (td == 0 || td == tb) return mv;
    int tx = (16384 + (td < 0 ? -td : td) / 2) / td;
    int dist_scale = clip3(-4096, 4095, (tb * tx + 32) >> 6);
    int sx = dist_scale * (int)mv.x;
    int sy = dist_scale * (int)mv.y;
    struct hevc_mv out;
    out.x = (int16_t)clip3(-32768, 32767, (sx + 127 + (sx < 0 ? 1 : 0)) >> 8);
    out.y = (int16_t)clip3(-32768, 32767, (sy + 127 + (sy < 0 ? 1 : 0)) >> 8);
    return out;
}

/* Check neighbor for matching POC (scaled==0) or any short-term ref (scaled==1) */
static int check_amvp_nb(const struct hevc_dec *dec, int xPb, int yPb, int xNb, int yNb,
                         int list, int target_poc, int scaled, struct hevc_mv *out_mv) {
    struct hevc_mvf m;
    if (!get_nb_mvf(dec, xPb, yPb, xNb, yNb, &m)) return 0;
    const struct hevc_slice_hdr *sh = &dec->sh;
    int other = list ^ 1;

    if (!scaled) {
        if ((m.pred_flag & (1U << list)) && m.ref_idx[list] >= 0) {
            int npoc = (list == 0) ? sh->ref_poc_l0[m.ref_idx[list]] : sh->ref_poc_l1[m.ref_idx[list]];
            if (npoc == target_poc) { *out_mv = m.mv[list]; return 1; }
        }
        if ((m.pred_flag & (1U << other)) && m.ref_idx[other] >= 0) {
            int npoc = (other == 0) ? sh->ref_poc_l0[m.ref_idx[other]] : sh->ref_poc_l1[m.ref_idx[other]];
            if (npoc == target_poc) { *out_mv = m.mv[other]; return 1; }
        }
    } else {
        if ((m.pred_flag & (1U << list)) && m.ref_idx[list] >= 0) {
            int npoc = (list == 0) ? sh->ref_poc_l0[m.ref_idx[list]] : sh->ref_poc_l1[m.ref_idx[list]];
            *out_mv = scale_mv(m.mv[list], sh->poc, npoc, target_poc);
            return 1;
        }
        if ((m.pred_flag & (1U << other)) && m.ref_idx[other] >= 0) {
            int npoc = (other == 0) ? sh->ref_poc_l0[m.ref_idx[other]] : sh->ref_poc_l1[m.ref_idx[other]];
            *out_mv = scale_mv(m.mv[other], sh->poc, npoc, target_poc);
            return 1;
        }
    }
    return 0;
}

/* §8.5.3.2.5 Derivation process for luma motion vector prediction (AMVP) */
void hevc_derive_amvp_mv(struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
                         int list, int ref_idx, int mvp_flag, struct hevc_mv *out_mvp) {
    const struct hevc_slice_hdr *sh = &dec->sh;
    int target_poc = (list == 0) ? sh->ref_poc_l0[ref_idx] : sh->ref_poc_l1[ref_idx];

    struct hevc_mv mvA = {0, 0}, mvB = {0, 0};
    int avA = 0, is_scaled_A = 0;
    int avB = 0;

    int xA0 = xPb - 1,         yA0 = yPb + nPbH;
    int xA1 = xPb - 1,         yA1 = yPb + nPbH - 1;
    int xB0 = xPb + nPbW,      yB0 = yPb - 1;
    int xB1 = xPb + nPbW - 1,  yB1 = yPb - 1;
    int xB2 = xPb - 1,         yB2 = yPb - 1;

    /* Candidate A: A0/A1 unscaled first, then A0/A1 scaled (§8.5.3.2.6: isScaledFlagLX = availableFlagLXA!) */
    if (check_amvp_nb(dec, xPb, yPb, xA0, yA0, list, target_poc, 0, &mvA) ||
        check_amvp_nb(dec, xPb, yPb, xA1, yA1, list, target_poc, 0, &mvA) ||
        check_amvp_nb(dec, xPb, yPb, xA0, yA0, list, target_poc, 1, &mvA) ||
        check_amvp_nb(dec, xPb, yPb, xA1, yA1, list, target_poc, 1, &mvA)) {
        avA = 1;
        is_scaled_A = 1;
    }

    /* Candidate B: B0/B1/B2 unscaled first; if !isScaledFlagLX, move unscaled B -> A and try scaled B! */
    int avB_unsc = (check_amvp_nb(dec, xPb, yPb, xB0, yB0, list, target_poc, 0, &mvB) ||
                    check_amvp_nb(dec, xPb, yPb, xB1, yB1, list, target_poc, 0, &mvB) ||
                    check_amvp_nb(dec, xPb, yPb, xB2, yB2, list, target_poc, 0, &mvB));
    if (avB_unsc) avB = 1;
    if (!is_scaled_A) {
        if (avB_unsc) {
            mvA = mvB; avA = 1; avB = 0;
        }
        if (check_amvp_nb(dec, xPb, yPb, xB0, yB0, list, target_poc, 1, &mvB) ||
            check_amvp_nb(dec, xPb, yPb, xB1, yB1, list, target_poc, 1, &mvB) ||
            check_amvp_nb(dec, xPb, yPb, xB2, yB2, list, target_poc, 1, &mvB)) {
            avB = 1;
        }
    }

    struct hevc_mv list_cand[2];
    int n = 0;
    if (avA) list_cand[n++] = mvA;
    if (avB && (!avA || mvB.x != mvA.x || mvB.y != mvA.y)) {
        if (n < 2) list_cand[n++] = mvB;
    }
    while (n < 2) {
        list_cand[n].x = 0;
        list_cand[n].y = 0;
        n++;
    }
    *out_mvp = list_cand[mvp_flag & 1];
}
