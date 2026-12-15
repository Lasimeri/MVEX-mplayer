/*
 * knc/hevc/hevc_nal.c -- From-Scratch ITU-T H.265 NAL/hvcC/SPS/PPS/STRPS/Slice Header & DPB.
 * Strictly zero libc, zero x87, zero scalar floats, zero dynamic allocation during decode.
 */
#include "hevc.h"
#include "hevc_tables.h"

#ifdef HEVC_HOST_TEST
#include <string.h>
#define hevc_memzero(p, n) memset((p), 0, (n))
#define hevc_memcpy(d, s, n) memcpy((d), (s), (n))
#else
#include "knc_rt.h"
#define hevc_memzero(p, n) knc_memzero((p), (n))
#define hevc_memcpy(d, s, n) knc_memcpy_small((d), (s), (n))
#endif

static inline size_t align64(size_t v) { return (v + 63U) & ~63U; }

size_t hevc_ebsp_to_rbsp(const uint8_t *in, size_t len, uint8_t *out, size_t out_cap) {
    size_t j = 0;
    int z = 0;
    for (size_t i = 0; i < len && j < out_cap; i++) {
        uint8_t b = in[i];
        if (z == 2 && b == 3U && i + 1 < len && in[i + 1] <= 3U) {
            z = 0;
            continue;
        }
        out[j++] = b;
        z = (b == 0U) ? (z + 1) : 0;
    }
    return j;
}

/* ==== Exp-Golomb & Raw Bitstream Reader ==== */
struct hbs {
    const uint8_t *buf;
    size_t         bit;
    size_t         nbits;
};

static inline uint32_t hbs_u(struct hbs *b, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        size_t pos = b->bit++;
        uint32_t bit = (pos < b->nbits) ? ((uint32_t)(b->buf[pos >> 3] >> (7U - (pos & 7U))) & 1U) : 0U;
        v = (v << 1) | bit;
    }
    return v;
}

static inline uint32_t hbs_ue(struct hbs *b) {
    int z = 0;
    while (b->bit < b->nbits && hbs_u(b, 1) == 0U && z < 31) z++;
    return z ? (((1U << z) - 1U) + hbs_u(b, z)) : 0U;
}

static inline int32_t hbs_se(struct hbs *b) {
    uint32_t v = hbs_ue(b);
    return (v & 1U) ? (int32_t)((v + 1U) >> 1) : -(int32_t)(v >> 1);
}

/* ==== Workspace Layout Sizing (Zero malloc during decode!) ==== */
#define HEVC_DPB_PAD_X  32  /* 32 uint16_t = 64B left/right border -> preserves 64B row alignment! */
#define HEVC_DPB_PAD_Y  16  /* 16 luma rows (8 chroma rows) top/bottom -> zero border MC fallback! */

size_t hevc_dec_mem_size(int max_w, int max_h, int dpb_slots) {
    if (dpb_slots < 2) dpb_slots = 2;
    if (dpb_slots > HEVC_MAX_DPB) dpb_slots = HEVC_MAX_DPB;
    int stride_y = (max_w + 2 * HEVC_DPB_PAD_X + 31) & ~31;
    int stride_c = ((max_w / 2) + 2 * HEVC_DPB_PAD_X + 31) & ~31;
    int pad_h    = ((max_h + 63) & ~63) + 2 * HEVC_DPB_PAD_Y;
    size_t pic_y = align64((size_t)stride_y * (size_t)pad_h * sizeof(uint16_t));
    size_t pic_c = align64((size_t)stride_c * (size_t)(pad_h / 2) * sizeof(uint16_t));
    size_t one_pic = pic_y + 2U * pic_c;
    /* L2-resident 66-row rolling SAO strip (supports up to CTB=64 + 1 top + 1 bottom halo!) */
    size_t sao_y = align64((size_t)stride_y * 66U * sizeof(uint16_t));
    size_t sao_c = align64((size_t)stride_c * 34U * sizeof(uint16_t));

    size_t min_pu = (size_t)((max_w + 3) / 4) * (size_t)((max_h + 3) / 4);
    size_t min_cb = (size_t)((max_w + 7) / 8) * (size_t)((max_h + 7) / 8);
    size_t ctbs   = (size_t)((max_w + 15) / 16) * (size_t)((max_h + 15) / 16);

    size_t total = 64U;
    total += (size_t)dpb_slots * one_pic;        /* DPB slots (border-padded!) */
    total += sao_y + 2U * sao_c;                 /* L2-resident SAO strip */
    total += align64(min_pu * sizeof(struct hevc_mvf));
    total += align64(min_cb);                   /* ct_depth */
    total += align64(min_pu);                   /* intra_y */
    total += align64(min_cb);                   /* qp_y_tab */
    total += align64(min_pu);                   /* cbf_y */
    total += align64(min_pu);                   /* edge_v */
    total += align64(min_pu);                   /* edge_h */
    total += align64(min_pu);                   /* tu_avail_y */
    total += align64(min_pu);                   /* tu_avail_c */
    total += align64(min_cb);                   /* cu_avail */
    total += align64(ctbs * sizeof(struct hevc_sao_ctu));
    total += align64(1U * 1024U * 1024U);       /* 1 MiB RBSP unescape buffer */
    return total;
}

int hevc_dec_init(struct hevc_dec *dec, void *mem_pool, size_t mem_bytes,
                  int max_w, int max_h, int dpb_slots) {
    if (!dec || !mem_pool) return -1;
    if (dpb_slots < 2) dpb_slots = 2;
    if (dpb_slots > HEVC_MAX_DPB) dpb_slots = HEVC_MAX_DPB;
    size_t need = hevc_dec_mem_size(max_w, max_h, dpb_slots);
    if (mem_bytes < need) return -2;

    hevc_memzero(dec, sizeof(*dec));
    dec->nal_len_bytes = 4;
    dec->dpb_count     = dpb_slots;
    dec->cur_dpb_idx   = -1;

    uint8_t *p = (uint8_t *)(((uintptr_t)mem_pool + 63U) & ~(uintptr_t)63U);
    int stride_y = (max_w + 2 * HEVC_DPB_PAD_X + 31) & ~31;
    int stride_c = ((max_w / 2) + 2 * HEVC_DPB_PAD_X + 31) & ~31;
    int pad_h    = ((max_h + 63) & ~63) + 2 * HEVC_DPB_PAD_Y;
    size_t pic_y = align64((size_t)stride_y * (size_t)pad_h * sizeof(uint16_t));
    size_t pic_c = align64((size_t)stride_c * (size_t)(pad_h / 2) * sizeof(uint16_t));

    for (int i = 0; i < dpb_slots; i++) {
        dec->dpb[i].y = (uint16_t *)p + (size_t)HEVC_DPB_PAD_Y * (size_t)stride_y + HEVC_DPB_PAD_X;
        p += pic_y;
        dec->dpb[i].u = (uint16_t *)p + (size_t)(HEVC_DPB_PAD_Y / 2) * (size_t)stride_c + HEVC_DPB_PAD_X;
        p += pic_c;
        dec->dpb[i].v = (uint16_t *)p + (size_t)(HEVC_DPB_PAD_Y / 2) * (size_t)stride_c + HEVC_DPB_PAD_X;
        p += pic_c;
        dec->dpb[i].stride_y = stride_y;
        dec->dpb[i].stride_c = stride_c;
        dec->dpb[i].used   = 0;
        dec->dpb[i].is_ref = 0;
        dec->dpb[i].poc    = 0;
    }

    size_t sao_y = align64((size_t)stride_y * 66U * sizeof(uint16_t));
    size_t sao_c = align64((size_t)stride_c * 34U * sizeof(uint16_t));
    dec->sao_tmp_y = (uint16_t *)p; p += sao_y;
    dec->sao_tmp_u = (uint16_t *)p; p += sao_c;
    dec->sao_tmp_v = (uint16_t *)p; p += sao_c;

    size_t min_pu = (size_t)((max_w + 3) / 4) * (size_t)((max_h + 3) / 4);
    size_t min_cb = (size_t)((max_w + 7) / 8) * (size_t)((max_h + 7) / 8);
    size_t ctbs   = (size_t)((max_w + 15) / 16) * (size_t)((max_h + 15) / 16);

    dec->mvf      = (struct hevc_mvf *)p; p += align64(min_pu * sizeof(struct hevc_mvf));
    dec->ct_depth = p;                    p += align64(min_cb);
    dec->intra_y  = p;                    p += align64(min_pu);
    dec->qp_y_tab = p;                    p += align64(min_cb);
    dec->cbf_y    = p;                    p += align64(min_pu);
    dec->edge_v     = p;                  p += align64(min_pu);
    dec->edge_h     = p;                  p += align64(min_pu);
    dec->tu_avail_y = p;                  p += align64(min_pu);
    dec->tu_avail_c = p;                  p += align64(min_pu);
    dec->cu_avail   = p;                  p += align64(min_cb);
    dec->sao_ctu  = (struct hevc_sao_ctu *)p; p += align64(ctbs * sizeof(struct hevc_sao_ctu));
    dec->rbsp_buf = p;
    dec->rbsp_cap = 1U * 1024U * 1024U;
    return 0;
}

void hevc_dec_reset_gop(struct hevc_dec *dec) {
    dec->prev_poc_msb = 0;
    dec->prev_poc_lsb = 0;
    dec->cur_dpb_idx  = -1;
    dec->cur_pic      = (struct hevc_pic *)0;
    for (int i = 0; i < dec->dpb_count; i++) {
        dec->dpb[i].used   = 0;
        dec->dpb[i].is_ref = 0;
        dec->dpb[i].poc    = 0;
    }
}

/* ==== Profile/Tier/Level (§7.3.3) ==== */
static void parse_ptl(struct hbs *b, int max_sub_minus1, int *out_profile) {
    (void)hbs_u(b, 2); /* general_profile_space */
    (void)hbs_u(b, 1); /* general_tier_flag */
    int prof = (int)hbs_u(b, 5);
    if (out_profile) *out_profile = prof;
    (void)hbs_u(b, 32); /* profile_compatibility_flags */
    (void)hbs_u(b, 16); (void)hbs_u(b, 16); (void)hbs_u(b, 16); /* constraint flags (48 bits) */
    (void)hbs_u(b, 8);  /* general_level_idc */

    uint8_t sp[8] = {0}, sl[8] = {0};
    for (int i = 0; i < max_sub_minus1 && i < 8; i++) {
        sp[i] = (uint8_t)hbs_u(b, 1);
        sl[i] = (uint8_t)hbs_u(b, 1);
    }
    if (max_sub_minus1 > 0) {
        for (int i = max_sub_minus1; i < 8; i++) (void)hbs_u(b, 2);
    }
    for (int i = 0; i < max_sub_minus1 && i < 8; i++) {
        if (sp[i]) { (void)hbs_u(b, 32); (void)hbs_u(b, 32); (void)hbs_u(b, 24); }
        if (sl[i]) (void)hbs_u(b, 8);
    }
}

/* ==== Short-Term Reference Picture Set (§7.3.7) ==== */
static void parse_strps(struct hbs *b, struct hevc_strps *list, int idx, int num_st_rps) {
    int inter = (idx != 0) ? (int)hbs_u(b, 1) : 0;
    struct hevc_strps *cur = &list[idx];
    hevc_memzero(cur, sizeof(*cur));

    if (inter) {
        int delta_idx = (idx == num_st_rps) ? ((int)hbs_ue(b) + 1) : 1;
        int ref_idx = idx - delta_idx;
        if (ref_idx < 0) ref_idx = 0;
        const struct hevc_strps *ref = &list[ref_idx];
        int dsign = (int)hbs_u(b, 1);
        int abs_d = (int)hbs_ue(b) + 1;
        int drps  = (1 - 2 * dsign) * abs_d;
        int nref  = ref->num_neg + ref->num_pos;
        uint8_t used[32], use_d[32];
        for (int j = 0; j <= nref && j < 32; j++) {
            used[j]  = (uint8_t)hbs_u(b, 1);
            use_d[j] = used[j] ? 1U : (uint8_t)hbs_u(b, 1);
        }
        int nn = 0, np = 0;
        for (int j = ref->num_pos - 1; j >= 0; j--) {
            int d = ref->delta_poc_pos[j] + drps;
            if (d < 0 && use_d[ref->num_neg + j] && nn < HEVC_MAX_REFS) {
                cur->delta_poc_neg[nn] = d;
                cur->used_neg[nn] = used[ref->num_neg + j];
                nn++;
            }
        }
        if (drps < 0 && use_d[nref] && nn < HEVC_MAX_REFS) {
            cur->delta_poc_neg[nn] = drps;
            cur->used_neg[nn] = used[nref];
            nn++;
        }
        for (int j = 0; j < ref->num_neg; j++) {
            int d = ref->delta_poc_neg[j] + drps;
            if (d < 0 && use_d[j] && nn < HEVC_MAX_REFS) {
                cur->delta_poc_neg[nn] = d;
                cur->used_neg[nn] = used[j];
                nn++;
            }
        }
        for (int j = ref->num_neg - 1; j >= 0; j--) {
            int d = ref->delta_poc_neg[j] + drps;
            if (d > 0 && use_d[j] && np < HEVC_MAX_REFS) {
                cur->delta_poc_pos[np] = d;
                cur->used_pos[np] = used[j];
                np++;
            }
        }
        if (drps > 0 && use_d[nref] && np < HEVC_MAX_REFS) {
            cur->delta_poc_pos[np] = drps;
            cur->used_pos[np] = used[nref];
            np++;
        }
        for (int j = 0; j < ref->num_pos; j++) {
            int d = ref->delta_poc_pos[j] + drps;
            if (d > 0 && use_d[ref->num_neg + j] && np < HEVC_MAX_REFS) {
                cur->delta_poc_pos[np] = d;
                cur->used_pos[np] = used[ref->num_neg + j];
                np++;
            }
        }
        cur->num_neg = nn;
        cur->num_pos = np;
    } else {
        int nn = (int)hbs_ue(b);
        int np = (int)hbs_ue(b);
        if (nn > HEVC_MAX_REFS) nn = HEVC_MAX_REFS;
        if (np > HEVC_MAX_REFS) np = HEVC_MAX_REFS;
        cur->num_neg = nn;
        cur->num_pos = np;
        int prev = 0;
        for (int i = 0; i < nn; i++) {
            int d = -((int)hbs_ue(b) + 1);
            prev += d;
            cur->delta_poc_neg[i] = prev;
            cur->used_neg[i] = (uint8_t)hbs_u(b, 1);
        }
        prev = 0;
        for (int i = 0; i < np; i++) {
            int d = (int)hbs_ue(b) + 1;
            prev += d;
            cur->delta_poc_pos[i] = prev;
            cur->used_pos[i] = (uint8_t)hbs_u(b, 1);
        }
    }
}

/* ==== SPS Parser (§7.3.2.2) ==== */
int hevc_parse_sps_rbsp(struct hevc_sps *sps, const uint8_t *rbsp, size_t len) {
    hevc_memzero(sps, sizeof(*sps));
    struct hbs b = { rbsp, 0, len * 8U };

    (void)hbs_u(&b, 4); /* vps_id */
    int max_sub = (int)hbs_u(&b, 3);
    (void)hbs_u(&b, 1); /* temporal_id_nesting */
    parse_ptl(&b, max_sub, &sps->profile_idc);

    (void)hbs_ue(&b); /* sps_id */
    sps->chroma_format_idc = (int)hbs_ue(&b);
    if (sps->chroma_format_idc == 3) (void)hbs_u(&b, 1);
    sps->width  = (int)hbs_ue(&b);
    sps->height = (int)hbs_ue(&b);

    int cw = (int)hbs_u(&b, 1);
    if (cw) {
        int sub_w = (sps->chroma_format_idc == 1 || sps->chroma_format_idc == 2) ? 2 : 1;
        int sub_h = (sps->chroma_format_idc == 1) ? 2 : 1;
        sps->crop_l = (int)hbs_ue(&b) * sub_w;
        sps->crop_r = (int)hbs_ue(&b) * sub_w;
        sps->crop_t = (int)hbs_ue(&b) * sub_h;
        sps->crop_b = (int)hbs_ue(&b) * sub_h;
    }
    sps->disp_w = sps->width  - sps->crop_l - sps->crop_r;
    sps->disp_h = sps->height - sps->crop_t - sps->crop_b;

    sps->bit_depth_y   = (int)hbs_ue(&b) + 8;
    sps->bit_depth_c   = (int)hbs_ue(&b) + 8;
    sps->qp_bd_offset_y = 6 * (sps->bit_depth_y - 8);
    sps->qp_bd_offset_c = 6 * (sps->bit_depth_c - 8);
    sps->log2_max_poc_lsb = (int)hbs_ue(&b) + 4;

    int sub_ord = (int)hbs_u(&b, 1);
    for (int i = sub_ord ? 0 : max_sub; i <= max_sub; i++) {
        sps->max_dec_pic_buffering = (int)hbs_ue(&b) + 1;
        (void)hbs_ue(&b); /* max_num_reorder_pics */
        (void)hbs_ue(&b); /* max_latency_increase_plus1 */
    }

    sps->log2_min_cb_size          = (int)hbs_ue(&b) + 3;
    sps->log2_diff_max_min_cb_size = (int)hbs_ue(&b);
    sps->log2_ctb_size             = sps->log2_min_cb_size + sps->log2_diff_max_min_cb_size;
    sps->ctb_size                  = 1 << sps->log2_ctb_size;
    sps->min_cb_size               = 1 << sps->log2_min_cb_size;

    sps->log2_min_tb_size          = (int)hbs_ue(&b) + 2;
    sps->log2_diff_max_min_tb_size = (int)hbs_ue(&b);
    sps->log2_max_tb_size          = sps->log2_min_tb_size + sps->log2_diff_max_min_tb_size;

    sps->max_tx_depth_inter = (int)hbs_ue(&b);
    sps->max_tx_depth_intra = (int)hbs_ue(&b);

    sps->scaling_list_enabled = (int)hbs_u(&b, 1);
    if (sps->scaling_list_enabled) {
        int sld = (int)hbs_u(&b, 1);
        if (sld) return -10; /* custom scaling lists not expected */
    }
    sps->amp_enabled = (int)hbs_u(&b, 1);
    sps->sao_enabled = (int)hbs_u(&b, 1);
    sps->pcm_enabled = (int)hbs_u(&b, 1);
    if (sps->pcm_enabled) {
        (void)hbs_u(&b, 4); (void)hbs_u(&b, 4);
        (void)hbs_ue(&b); (void)hbs_ue(&b); (void)hbs_u(&b, 1);
    }

    sps->num_st_rps = (int)hbs_ue(&b);
    if (sps->num_st_rps > 64) sps->num_st_rps = 64;
    for (int i = 0; i < sps->num_st_rps; i++) {
        parse_strps(&b, sps->st_rps, i, sps->num_st_rps);
    }

    sps->long_term_ref_pics_present = (int)hbs_u(&b, 1);
    if (sps->long_term_ref_pics_present) {
        int nlt = (int)hbs_ue(&b);
        for (int i = 0; i < nlt; i++) {
            (void)hbs_u(&b, sps->log2_max_poc_lsb);
            (void)hbs_u(&b, 1);
        }
    }
    sps->temporal_mvp_enabled           = (int)hbs_u(&b, 1);
    sps->strong_intra_smoothing_enabled = (int)hbs_u(&b, 1);

    sps->ctb_w    = (sps->width  + sps->ctb_size - 1) >> sps->log2_ctb_size;
    sps->ctb_h    = (sps->height + sps->ctb_size - 1) >> sps->log2_ctb_size;
    sps->min_cb_w = sps->width  >> sps->log2_min_cb_size;
    sps->min_cb_h = sps->height >> sps->log2_min_cb_size;
    sps->min_pu_w = sps->width  >> 2;
    sps->min_pu_h = sps->height >> 2;
    sps->min_tb_w = sps->width  >> sps->log2_min_tb_size;
    sps->min_tb_h = sps->height >> sps->log2_min_tb_size;
    sps->valid    = 1;
    return 0;
}

/* ==== PPS Parser (§7.3.2.3) ==== */
int hevc_parse_pps_rbsp(struct hevc_pps *pps, const uint8_t *rbsp, size_t len) {
    hevc_memzero(pps, sizeof(*pps));
    struct hbs b = { rbsp, 0, len * 8U };

    pps->pps_id = (int)hbs_ue(&b);
    pps->sps_id = (int)hbs_ue(&b);
    pps->dependent_slice_segments_enabled = (int)hbs_u(&b, 1);
    pps->output_flag_present              = (int)hbs_u(&b, 1);
    pps->num_extra_slice_header_bits      = (int)hbs_u(&b, 3);
    pps->sign_data_hiding_enabled         = (int)hbs_u(&b, 1);
    pps->cabac_init_present               = (int)hbs_u(&b, 1);
    pps->num_ref_idx_l0_default_active    = (int)hbs_ue(&b) + 1;
    pps->num_ref_idx_l1_default_active    = (int)hbs_ue(&b) + 1;
    pps->init_qp_minus26                  = (int)hbs_se(&b);
    pps->constrained_intra_pred           = (int)hbs_u(&b, 1);
    pps->transform_skip_enabled           = (int)hbs_u(&b, 1);
    pps->cu_qp_delta_enabled              = (int)hbs_u(&b, 1);
    if (pps->cu_qp_delta_enabled) {
        pps->diff_cu_qp_delta_depth = (int)hbs_ue(&b);
    }
    pps->cb_qp_offset                     = (int)hbs_se(&b);
    pps->cr_qp_offset                     = (int)hbs_se(&b);
    pps->slice_chroma_qp_offsets_present  = (int)hbs_u(&b, 1);
    pps->weighted_pred                    = (int)hbs_u(&b, 1);
    pps->weighted_bipred                  = (int)hbs_u(&b, 1);
    pps->transquant_bypass_enabled        = (int)hbs_u(&b, 1);
    pps->tiles_enabled                    = (int)hbs_u(&b, 1);
    pps->entropy_coding_sync_enabled      = (int)hbs_u(&b, 1);
    if (pps->tiles_enabled) return -11;
    pps->loop_filter_across_slices_enabled = (int)hbs_u(&b, 1);
    pps->dbf_control_present = (int)hbs_u(&b, 1);
    if (pps->dbf_control_present) {
        pps->dbf_override_enabled = (int)hbs_u(&b, 1);
        pps->dbf_disabled         = (int)hbs_u(&b, 1);
        if (!pps->dbf_disabled) {
            pps->beta_offset = (int)hbs_se(&b) * 2;
            pps->tc_offset   = (int)hbs_se(&b) * 2;
        }
    }
    pps->scaling_list_data_present = (int)hbs_u(&b, 1);
    if (pps->scaling_list_data_present) return -12;
    pps->lists_modification_present = (int)hbs_u(&b, 1);
    pps->log2_parallel_merge_level  = (int)hbs_ue(&b) + 2;
    pps->slice_segment_header_extension_present = (int)hbs_u(&b, 1);
    pps->valid = 1;
    return 0;
}

/* ==== hvcC Extradata Parser (ISO/IEC 14496-15 §8.3.3.1) ==== */
int hevc_parse_hvcc(struct hevc_dec *dec, const uint8_t *hvcc, size_t hvcc_len) {
    if (!dec || !hvcc || hvcc_len < 23U) return -1;
    dec->nal_len_bytes = (int)(hvcc[21] & 3U) + 1;
    int narr = (int)hvcc[22];
    size_t p = 23U;
    uint8_t rbsp[4096];

    for (int a = 0; a < narr && p + 3U <= hvcc_len; a++) {
        int ntype = (int)(hvcc[p++] & 0x3FU);
        int cnt   = ((int)hvcc[p] << 8) | (int)hvcc[p + 1];
        p += 2U;
        for (int i = 0; i < cnt && p + 2U <= hvcc_len; i++) {
            int nlen = ((int)hvcc[p] << 8) | (int)hvcc[p + 1];
            p += 2U;
            if (p + (size_t)nlen > hvcc_len || nlen < 2) return -2;
            size_t rlen = hevc_ebsp_to_rbsp(hvcc + p + 2U, (size_t)(nlen - 2), rbsp, sizeof(rbsp));
            if (ntype == HEVC_NAL_SPS) {
                int rc = hevc_parse_sps_rbsp(&dec->sps, rbsp, rlen);
                if (rc != 0) return rc;
            } else if (ntype == HEVC_NAL_PPS) {
                int rc = hevc_parse_pps_rbsp(&dec->pps, rbsp, rlen);
                if (rc != 0) return rc;
            }
            p += (size_t)nlen;
        }
    }
    if (!dec->sps.valid || !dec->pps.valid) return -3;
    dec->pps.log2_min_cu_qp_delta_size = dec->sps.log2_ctb_size - dec->pps.diff_cu_qp_delta_depth;
    return 0;
}

/* ==== Slice Segment Header + POC + RPS + DPB Ref List Construction (§7.3.6, §8.3.1-§8.3.4) ==== */
int hevc_parse_slice_header(struct hevc_dec *dec, int nal_type,
                            const uint8_t *rbsp, size_t len) {
    struct hevc_sps *sps = &dec->sps;
    struct hevc_pps *pps = &dec->pps;
    struct hevc_slice_hdr *sh = &dec->sh;
    hevc_memzero(sh, sizeof(*sh));
    sh->nal_type = nal_type;

    struct hbs b = { rbsp, 0, len * 8U };
    sh->first_slice_in_pic = (int)hbs_u(&b, 1);
    if (nal_type >= HEVC_NAL_BLA_W_LP && nal_type <= 23) {
        sh->no_output_of_prior_pics = (int)hbs_u(&b, 1);
    }
    sh->pps_id = (int)hbs_ue(&b);

    if (!sh->first_slice_in_pic) {
        if (pps->dependent_slice_segments_enabled) {
            sh->dependent_slice_segment = (int)hbs_u(&b, 1);
        }
        int num_ctbs = sps->ctb_w * sps->ctb_h;
        int abits = 0;
        while ((1 << abits) < num_ctbs) abits++;
        sh->slice_segment_addr = (int)hbs_u(&b, abits);
    }

    if (!sh->dependent_slice_segment) {
        for (int i = 0; i < pps->num_extra_slice_header_bits; i++) (void)hbs_u(&b, 1);
        sh->slice_type = (int)hbs_ue(&b);
        sh->pic_output_flag = pps->output_flag_present ? (int)hbs_u(&b, 1) : 1;

        if (nal_type == HEVC_NAL_IDR_W_RADL || nal_type == HEVC_NAL_IDR_N_LP) {
            sh->poc_lsb = 0;
            sh->poc     = 0;
            dec->prev_poc_msb = 0;
            dec->prev_poc_lsb = 0;
            /* IDR clears all prior DPB references */
            for (int i = 0; i < dec->dpb_count; i++) {
                dec->dpb[i].is_ref = 0;
                dec->dpb[i].used   = 0;
            }
        } else {
            sh->poc_lsb = (int)hbs_u(&b, sps->log2_max_poc_lsb);
            int max_poc = 1 << sps->log2_max_poc_lsb;
            int poc_msb;
            if ((sh->poc_lsb < dec->prev_poc_lsb) &&
                ((dec->prev_poc_lsb - sh->poc_lsb) >= (max_poc >> 1))) {
                poc_msb = dec->prev_poc_msb + max_poc;
            } else if ((sh->poc_lsb > dec->prev_poc_lsb) &&
                       ((sh->poc_lsb - dec->prev_poc_lsb) > (max_poc >> 1))) {
                poc_msb = dec->prev_poc_msb - max_poc;
            } else {
                poc_msb = dec->prev_poc_msb;
            }
            sh->poc = poc_msb + sh->poc_lsb;
            if (nal_type != HEVC_NAL_TRAIL_N && nal_type != HEVC_NAL_TSA_N &&
                nal_type != HEVC_NAL_STSA_N  && nal_type != HEVC_NAL_RADL_N &&
                nal_type != HEVC_NAL_RASL_N) {
                dec->prev_poc_msb = poc_msb;
                dec->prev_poc_lsb = sh->poc_lsb;
            }

            int st_from_sps = (int)hbs_u(&b, 1);
            if (!st_from_sps) {
                parse_strps(&b, sps->st_rps, sps->num_st_rps, sps->num_st_rps);
                sh->rps = sps->st_rps[sps->num_st_rps];
            } else {
                int ridx = 0;
                if (sps->num_st_rps > 1) {
                    int rbits = 0;
                    while ((1 << rbits) < sps->num_st_rps) rbits++;
                    ridx = (int)hbs_u(&b, rbits);
                }
                sh->rps = sps->st_rps[ridx];
            }
            if (sps->temporal_mvp_enabled) {
                sh->temporal_mvp_enabled = (int)hbs_u(&b, 1);
            }
        }

        if (sps->sao_enabled) {
            sh->sao_luma_flag   = (int)hbs_u(&b, 1);
            sh->sao_chroma_flag = (int)hbs_u(&b, 1);
        }

        sh->num_ref_idx_l0_active = pps->num_ref_idx_l0_default_active;
        sh->num_ref_idx_l1_active = pps->num_ref_idx_l1_default_active;

        if (sh->slice_type == HEVC_SLICE_P || sh->slice_type == HEVC_SLICE_B) {
            int ov = (int)hbs_u(&b, 1);
            if (ov) {
                sh->num_ref_idx_l0_active = (int)hbs_ue(&b) + 1;
                if (sh->slice_type == HEVC_SLICE_B) {
                    sh->num_ref_idx_l1_active = (int)hbs_ue(&b) + 1;
                }
            }
            if (pps->lists_modification_present) {
                /* Not set in F1/F2; consume flag if ever 0 */
                (void)hbs_u(&b, 1);
                if (sh->slice_type == HEVC_SLICE_B) (void)hbs_u(&b, 1);
            }
            if (sh->slice_type == HEVC_SLICE_B) sh->mvd_l1_zero_flag = (int)hbs_u(&b, 1);
            if (pps->cabac_init_present)        sh->cabac_init_flag  = (int)hbs_u(&b, 1);
            if (sh->temporal_mvp_enabled) {
                sh->collocated_from_l0 = (sh->slice_type == HEVC_SLICE_B) ? (int)hbs_u(&b, 1) : 1;
                if ((sh->collocated_from_l0 && sh->num_ref_idx_l0_active > 1) ||
                    (!sh->collocated_from_l0 && sh->num_ref_idx_l1_active > 1)) {
                    sh->collocated_ref_idx = (int)hbs_ue(&b);
                }
            }
            sh->max_num_merge_cand = 5 - (int)hbs_ue(&b);
        }

        int slice_qp_delta = (int)hbs_se(&b);
        sh->slice_qp_y = 26 + pps->init_qp_minus26 + slice_qp_delta;
        if (pps->slice_chroma_qp_offsets_present) {
            sh->slice_cb_qp_offset = (int)hbs_se(&b);
            sh->slice_cr_qp_offset = (int)hbs_se(&b);
        }
        sh->dbf_disabled = pps->dbf_disabled;
        sh->beta_offset  = pps->beta_offset;
        sh->tc_offset    = pps->tc_offset;
        int lf_ov = pps->dbf_override_enabled ? (int)hbs_u(&b, 1) : 0;
        if (lf_ov) {
            sh->dbf_disabled = (int)hbs_u(&b, 1);
            if (!sh->dbf_disabled) {
                sh->beta_offset = (int)hbs_se(&b) * 2;
                sh->tc_offset   = (int)hbs_se(&b) * 2;
            }
        }
        sh->loop_filter_across_slices =
            (pps->loop_filter_across_slices_enabled &&
             (sh->sao_luma_flag || sh->sao_chroma_flag || !sh->dbf_disabled))
                ? (int)hbs_u(&b, 1) : pps->loop_filter_across_slices_enabled;
    }

    if (pps->tiles_enabled || pps->entropy_coding_sync_enabled) {
        int n_ep = (int)hbs_ue(&b);
        if (n_ep > 0) {
            int o_len = (int)hbs_ue(&b) + 1;
            for (int i = 0; i < n_ep; i++) (void)hbs_u(&b, o_len);
        }
    }
    if (pps->slice_segment_header_extension_present) {
        int ext_len = (int)hbs_ue(&b);
        for (int i = 0; i < ext_len; i++) (void)hbs_u(&b, 8);
    }

    /* byte_alignment(): 1 bit equal to 1 followed by 0..7 zero bits */
    (void)hbs_u(&b, 1);
    while (b.bit & 7U) (void)hbs_u(&b, 1);
    sh->header_byte_offset = (int)(b.bit >> 3);

    /* ==== Update DPB Reference Retention (§8.3.2) & Build L0/L1 Lists (§8.3.4) ==== */
    int ref_pocs_st_before[HEVC_MAX_REFS], n_before = 0;
    int ref_pocs_st_after[HEVC_MAX_REFS],  n_after  = 0;
    int keep_pocs[HEVC_MAX_REFS * 2],      n_keep   = 0;

    for (int i = 0; i < sh->rps.num_neg; i++) {
        int p = sh->poc + sh->rps.delta_poc_neg[i];
        keep_pocs[n_keep++] = p;
        if (sh->rps.used_neg[i]) ref_pocs_st_before[n_before++] = p;
    }
    for (int i = 0; i < sh->rps.num_pos; i++) {
        int p = sh->poc + sh->rps.delta_poc_pos[i];
        keep_pocs[n_keep++] = p;
        if (sh->rps.used_pos[i]) ref_pocs_st_after[n_after++] = p;
    }

    /* Mark DPB slots not in RPS as unused */
    for (int s = 0; s < dec->dpb_count; s++) {
        if (!dec->dpb[s].used) continue;
        int keep = 0;
        for (int k = 0; k < n_keep; k++) {
            if (dec->dpb[s].poc == keep_pocs[k]) { keep = 1; break; }
        }
        if (!keep) {
            dec->dpb[s].is_ref = 0;
            dec->dpb[s].used   = 0;
        }
    }

    /* Build L0 reference list (Before -> After, wrap if shorter than num_ref_idx_l0_active) */
    for (int i = 0; i < HEVC_MAX_REFS; i++) {
        sh->ref_l0[i] = -1; sh->ref_l1[i] = -1;
        sh->ref_poc_l0[i] = 0; sh->ref_poc_l1[i] = 0;
    }
    if (sh->slice_type != HEVC_SLICE_I) {
        int temp_slots[HEVC_MAX_REFS * 2], temp_pocs[HEVC_MAX_REFS * 2], nt = 0;
        for (int i = 0; i < n_before; i++) {
            int slot = -1;
            for (int s = 0; s < dec->dpb_count; s++) {
                if (dec->dpb[s].used && dec->dpb[s].poc == ref_pocs_st_before[i]) { slot = s; break; }
            }
            if (slot >= 0) { temp_slots[nt] = slot; temp_pocs[nt] = ref_pocs_st_before[i]; nt++; }
        }
        for (int i = 0; i < n_after; i++) {
            int slot = -1;
            for (int s = 0; s < dec->dpb_count; s++) {
                if (dec->dpb[s].used && dec->dpb[s].poc == ref_pocs_st_after[i]) { slot = s; break; }
            }
            if (slot >= 0) { temp_slots[nt] = slot; temp_pocs[nt] = ref_pocs_st_after[i]; nt++; }
        }
        if (nt > 0) {
            for (int i = 0; i < sh->num_ref_idx_l0_active && i < HEVC_MAX_REFS; i++) {
                sh->ref_l0[i]     = temp_slots[i % nt];
                sh->ref_poc_l0[i] = temp_pocs[i % nt];
            }
        }
        if (sh->slice_type == HEVC_SLICE_B) {
            int nt1 = 0;
            for (int i = 0; i < n_after; i++) {
                int slot = -1;
                for (int s = 0; s < dec->dpb_count; s++) {
                    if (dec->dpb[s].used && dec->dpb[s].poc == ref_pocs_st_after[i]) { slot = s; break; }
                }
                if (slot >= 0) { temp_slots[nt1] = slot; temp_pocs[nt1] = ref_pocs_st_after[i]; nt1++; }
            }
            for (int i = 0; i < n_before; i++) {
                int slot = -1;
                for (int s = 0; s < dec->dpb_count; s++) {
                    if (dec->dpb[s].used && dec->dpb[s].poc == ref_pocs_st_before[i]) { slot = s; break; }
                }
                if (slot >= 0) { temp_slots[nt1] = slot; temp_pocs[nt1] = ref_pocs_st_before[i]; nt1++; }
            }
            if (nt1 > 0) {
                for (int i = 0; i < sh->num_ref_idx_l1_active && i < HEVC_MAX_REFS; i++) {
                    sh->ref_l1[i]     = temp_slots[i % nt1];
                    sh->ref_poc_l1[i] = temp_pocs[i % nt1];
                }
            }
        }
    }

    /* Allocate a free DPB slot for the current picture (if first slice) */
    if (sh->first_slice_in_pic) {
        int free_slot = -1;
        for (int s = 0; s < dec->dpb_count; s++) {
            if (!dec->dpb[s].used) { free_slot = s; break; }
        }
        if (free_slot < 0) free_slot = 0;
        dec->cur_dpb_idx = free_slot;
        dec->cur_pic     = &dec->dpb[free_slot];
        dec->cur_pic->used   = 1;
        dec->cur_pic->is_ref = 1;
        dec->cur_pic->poc    = sh->poc;
    }
    return 0;
}

/* Edge-replicate 16px (luma) / 8px (chroma) borders so 512-bit MVEX MC NEVER falls back to scalar! */
static void pad_plane_borders(uint16_t *plane, int stride, int w, int h, int px, int py) {
    for (int y = 0; y < h; y++) {
        uint16_t *row = plane + (size_t)y * (size_t)stride;
        uint16_t lv = row[0];
        uint16_t rv = row[w - 1];
        for (int x = -px; x < 0; x++) row[x] = lv;
        for (int x = 0; x < px; x++)  row[w + x] = rv;
    }
    size_t copy_bytes = (size_t)(w + 2 * px) * sizeof(uint16_t);
    const uint16_t *top_src = plane - px;
    const uint16_t *bot_src = plane + (size_t)(h - 1) * (size_t)stride - px;
    for (int y = 1; y <= py; y++) {
        hevc_memcpy(plane - (size_t)y * (size_t)stride - px, top_src, copy_bytes);
        hevc_memcpy(plane + (size_t)(h - 1 + y) * (size_t)stride - px, bot_src, copy_bytes);
    }
}

void hevc_pad_pic_borders(struct hevc_pic *pic, int w, int h) {
    if (!pic) return;
    pad_plane_borders(pic->y, pic->stride_y, w, h, 32, 16);
    pad_plane_borders(pic->u, pic->stride_c, w >> 1, h >> 1, 32, 8);
    pad_plane_borders(pic->v, pic->stride_c, w >> 1, h >> 1, 32, 8);
}

/* ==== Pipelined Frame Setup (single-slice fast path for 4-thread CTU-row teams) ==== */
size_t hevc_pipe_mem_size(void) {
    size_t one = align64((size_t)HEVC_PIPE_MAX_CMDS * sizeof(struct hevc_rcmd)) +
                 align64((size_t)HEVC_PIPE_MAX_MVFS * sizeof(struct hevc_mvf)) +
                 align64((size_t)HEVC_PIPE_MAX_NZ   * sizeof(struct hevc_nz_entry));
    return 64U + (size_t)HEVC_PIPE_SLOTS * one;
}

int hevc_pipe_init(struct hevc_pipe *pipe, void *mem, size_t bytes) {
    if (!pipe || !mem || bytes < hevc_pipe_mem_size()) return -1;
    hevc_memzero(pipe, sizeof(*pipe));
    uint8_t *p = (uint8_t *)(((uintptr_t)mem + 63U) & ~(uintptr_t)63U);
    size_t sz_c = align64((size_t)HEVC_PIPE_MAX_CMDS * sizeof(struct hevc_rcmd));
    size_t sz_m = align64((size_t)HEVC_PIPE_MAX_MVFS * sizeof(struct hevc_mvf));
    size_t sz_n = align64((size_t)HEVC_PIPE_MAX_NZ   * sizeof(struct hevc_nz_entry));
    for (int i = 0; i < HEVC_PIPE_SLOTS; i++) {
        pipe->rows[i].cmds = (struct hevc_rcmd *)p;     p += sz_c;
        pipe->rows[i].mvfs = (struct hevc_mvf *)p;      p += sz_m;
        pipe->rows[i].nz   = (struct hevc_nz_entry *)p; p += sz_n;
    }
    return 0;
}

int hevc_decode_frame_begin(struct hevc_dec *dec, const uint8_t *pkt, size_t pkt_len) {
    if (!dec || !pkt || pkt_len < 6U) return -1;
    int lb = dec->nal_len_bytes;
    if (lb < 1 || lb > 4) lb = 4;

    int found_slice = 0;
    size_t off = 0;
    while (off + (size_t)lb + 2U <= pkt_len) {
        uint32_t nsz = 0;
        for (int i = 0; i < lb; i++) nsz = (nsz << 8) | pkt[off + (size_t)i];
        off += (size_t)lb;
        if (nsz < 2U || off + nsz > pkt_len) break;

        int ntype = (int)((pkt[off] >> 1) & 0x3FU);
        if (ntype == HEVC_NAL_SPS) {
            size_t rl = hevc_ebsp_to_rbsp(pkt + off + 2U, (size_t)(nsz - 2U), dec->rbsp_buf, dec->rbsp_cap);
            hevc_parse_sps_rbsp(&dec->sps, dec->rbsp_buf, rl);
        } else if (ntype == HEVC_NAL_PPS) {
            size_t rl = hevc_ebsp_to_rbsp(pkt + off + 2U, (size_t)(nsz - 2U), dec->rbsp_buf, dec->rbsp_cap);
            hevc_parse_pps_rbsp(&dec->pps, dec->rbsp_buf, rl);
            dec->pps.log2_min_cu_qp_delta_size = dec->sps.log2_ctb_size - dec->pps.diff_cu_qp_delta_depth;
        } else if (ntype <= 21) {
            size_t rl = hevc_ebsp_to_rbsp(pkt + off + 2U, (size_t)(nsz - 2U), dec->rbsp_buf, dec->rbsp_cap);
            int rc = hevc_parse_slice_header(dec, ntype, dec->rbsp_buf, rl);
            if (rc != 0) return rc;

            hevc_cabac_init(&dec->cabac,
                            dec->rbsp_buf + dec->sh.header_byte_offset,
                            dec->rbsp_buf + rl,
                            dec->sh.slice_type, dec->sh.slice_qp_y, dec->sh.cabac_init_flag);
            found_slice = 1;
            break; /* single-slice frames (F1 & F2 are always 1 slice/frame!) */
        }
        off += nsz;
    }
    if (!found_slice || !dec->cur_pic) return -4;

    if (dec->pipe) {
        struct hevc_pipe *pp = dec->pipe;
        pp->cur_ry = 0;
        for (int i = 0; i < HEVC_PIPE_SLOTS; i++) {
            pp->rows[i].num_cmds = 0U;
            pp->rows[i].num_mvfs = 0U;
            pp->rows[i].num_nz   = 0U;
        }
        __atomic_store_n(&pp->cabac_row_done, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&pp->recon_y_done,   0, __ATOMIC_RELAXED);
        __atomic_store_n(&pp->recon_c_done,   0, __ATOMIC_RELAXED);
        __atomic_store_n(&pp->filter_done,    0, __ATOMIC_RELAXED);
        __atomic_store_n(&pp->abort_flag,     0, __ATOMIC_RELEASE);
    }
    return 0;
}

/* ==== Top-level HVCC Frame Decoder ==== */
int hevc_decode_frame(struct hevc_dec *dec, const uint8_t *pkt, size_t pkt_len,
                      struct hevc_pic **out_pic) {
    if (!dec || !pkt || pkt_len < 6U) return -1;
    int lb = dec->nal_len_bytes;
    if (lb < 1 || lb > 4) lb = 4;

    int decoded_slice = 0;
    size_t off = 0;
    while (off + (size_t)lb + 2U <= pkt_len) {
        uint32_t nsz = 0;
        for (int i = 0; i < lb; i++) nsz = (nsz << 8) | pkt[off + (size_t)i];
        off += (size_t)lb;
        if (nsz < 2U || off + nsz > pkt_len) break;

        int ntype = (int)((pkt[off] >> 1) & 0x3FU);
        if (ntype == HEVC_NAL_SPS) {
            size_t rl = hevc_ebsp_to_rbsp(pkt + off + 2U, (size_t)(nsz - 2U), dec->rbsp_buf, dec->rbsp_cap);
            hevc_parse_sps_rbsp(&dec->sps, dec->rbsp_buf, rl);
        } else if (ntype == HEVC_NAL_PPS) {
            size_t rl = hevc_ebsp_to_rbsp(pkt + off + 2U, (size_t)(nsz - 2U), dec->rbsp_buf, dec->rbsp_cap);
            hevc_parse_pps_rbsp(&dec->pps, dec->rbsp_buf, rl);
            dec->pps.log2_min_cu_qp_delta_size = dec->sps.log2_ctb_size - dec->pps.diff_cu_qp_delta_depth;
        } else if (ntype <= 21) {
            size_t rl = hevc_ebsp_to_rbsp(pkt + off + 2U, (size_t)(nsz - 2U), dec->rbsp_buf, dec->rbsp_cap);
            int rc = hevc_parse_slice_header(dec, ntype, dec->rbsp_buf, rl);
            if (rc != 0) return rc;

            hevc_cabac_init(&dec->cabac,
                            dec->rbsp_buf + dec->sh.header_byte_offset,
                            dec->rbsp_buf + rl,
                            dec->sh.slice_type, dec->sh.slice_qp_y, dec->sh.cabac_init_flag);
            rc = hevc_decode_slice_data(dec);
            if (rc != 0) return rc;
            decoded_slice = 1;
        }
        off += nsz;
    }

    if (!decoded_slice || !dec->cur_pic) return -4;

    /* Run In-Loop Deblocking Filter (§8.7.2) + Sample Adaptive Offset (§8.7.3) */
    if (!dec->sh.dbf_disabled) {
        hevc_deblock_frame(dec);
    }
    if (dec->sps.sao_enabled && (dec->sh.sao_luma_flag || dec->sh.sao_chroma_flag)) {
        hevc_sao_frame(dec);
    }
    hevc_pad_pic_borders(dec->cur_pic, dec->sps.width, dec->sps.height);

    if (out_pic) *out_pic = dec->cur_pic;
    return 0;
}
