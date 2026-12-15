/*
 * knc/hevc/hevc_tables.h -- Normative ITU-T H.265 (2015-04) Main & Main 10 tables.
 */
#ifndef MVEX_HEVC_TABLES_H
#define MVEX_HEVC_TABLES_H

#include <stdint.h>

enum hevc_ctx_base {
    CTX_SAO_MERGE         = 0,   /* 1  ctx  (Table 9-5) */
    CTX_SAO_TYPE          = 1,   /* 1  ctx  (Table 9-6) */
    CTX_SPLIT_CU          = 2,   /* 3  ctxs (Table 9-7) */
    CTX_TRANSQUANT_BYPASS = 5,   /* 1  ctx  (Table 9-8) */
    CTX_CU_SKIP           = 6,   /* 3  ctxs (Table 9-9) */
    CTX_PRED_MODE         = 9,   /* 1  ctx  (Table 9-10) */
    CTX_PART_MODE         = 10,  /* 4  ctxs (Table 9-11) */
    CTX_PREV_INTRA_LUMA   = 14,  /* 1  ctx  (Table 9-12) */
    CTX_INTRA_CHROMA      = 15,  /* 1  ctx  (Table 9-13) */
    CTX_RQT_ROOT_CBF      = 16,  /* 1  ctx  (Table 9-14) */
    CTX_MERGE_FLAG        = 17,  /* 1  ctx  (Table 9-15) */
    CTX_MERGE_IDX         = 18,  /* 1  ctx  (Table 9-16) */
    CTX_INTER_PRED_IDC    = 19,  /* 5  ctxs (Table 9-17) */
    CTX_REF_IDX           = 24,  /* 2  ctxs (Table 9-18) */
    CTX_MVP_FLAG          = 26,  /* 1  ctx  (Table 9-19) */
    CTX_SPLIT_TX          = 27,  /* 3  ctxs (Table 9-20) */
    CTX_CBF_LUMA          = 30,  /* 2  ctxs (Table 9-21) */
    CTX_CBF_CHROMA        = 32,  /* 4  ctxs (Table 9-22) */
    CTX_MVD_GT0           = 36,  /* 1  ctx  (Table 9-23) */
    CTX_MVD_GT1           = 37,  /* 1  ctx  (Table 9-23) */
    CTX_CU_QP_DELTA_ABS   = 38,  /* 2  ctxs (Table 9-24) */
    CTX_TX_SKIP_Y         = 40,  /* 1  ctx  (Table 9-25) */
    CTX_TX_SKIP_C         = 41,  /* 1  ctx  (Table 9-25) */
    CTX_LAST_SIG_X        = 42,  /* 18 ctxs (Table 9-26) */
    CTX_LAST_SIG_Y        = 60,  /* 18 ctxs (Table 9-27) */
    CTX_CODED_SUBBLK      = 78,  /* 4  ctxs (Table 9-28) */
    CTX_SIG_COEFF         = 82,  /* 42 ctxs (Table 9-29) */
    CTX_COEFF_GT1         = 124, /* 24 ctxs (Table 9-30) */
    CTX_COEFF_GT2         = 148, /* 6  ctxs (Table 9-31) */
    CTX_NUM_TOTAL         = 154
};

extern const uint8_t hevc_cabac_init_val[3][CTX_NUM_TOTAL];
extern const uint8_t hevc_range_tab_lps[64][4];
extern const uint8_t hevc_trans_idx_lps[64];
extern const uint8_t hevc_trans_idx_mps[64];

extern const int8_t  hevc_qpc_table[58];
extern const uint8_t hevc_beta_table[52];
extern const uint8_t hevc_tc_table[54];
extern const int16_t hevc_level_scale[6];

extern const int8_t  hevc_intra_pred_angle[35];
extern const int16_t hevc_intra_inv_angle[35];
extern const int8_t  hevc_qpel_filter[4][8];
extern const int8_t  hevc_epel_filter[8][4];

/* ITU-T H.265 §8.6.4.2 exact transform matrices (row j = basis frequency j, col i = output i) */
extern const int8_t  hevc_dst4[4][4];
extern const int8_t  hevc_dct32[32][32];

/* Scan orders (0=diag, 1=horiz, 2=vert) for 2x2, 4x4, 8x8 */
extern const uint8_t hevc_scan_2x2[3][4][2];
extern const uint8_t hevc_scan_4x4[3][16][2];
extern const uint8_t hevc_scan_8x8[3][64][2];
extern const uint8_t hevc_inv_scan_2x2[3][4];
extern const uint8_t hevc_inv_scan_4x4[3][16];
extern const uint8_t hevc_inv_scan_8x8[3][64];
extern const uint8_t hevc_sig_ctx_4x4[16];
extern const uint8_t hevc_renorm_tab[256]; /* leading shift count to bring r in [1..255] >= 256 */

#endif /* MVEX_HEVC_TABLES_H */
