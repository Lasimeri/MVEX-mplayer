#ifndef HVR_VP9_TABLES_H
#define HVR_VP9_TABLES_H
#include <stdint.h>
extern __attribute__((visibility("hidden"))) const uint16_t hvr_pareto_table[1024];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_kf_y_mode_probs[900];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_kf_uv_mode_probs[90];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_coef_probs[1728];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_scan_4x4[16];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_scan_8x8[64];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_scan_16x16[256];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_scan_32x32[1024];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_row_scan_4x4[16], hvr_col_scan_4x4[16];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_row_scan_8x8[64], hvr_col_scan_8x8[64];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_row_scan_16x16[256], hvr_col_scan_16x16[256];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_dc_qlookup[768];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_ac_qlookup[768];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_partition_probs[48];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_inter_mode_probs[21];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_is_inter_prob[4];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_single_ref_prob[10];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_tx_probs[24];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_y_mode_probs[36];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_uv_mode_probs[90];
extern __attribute__((visibility("hidden"))) const uint16_t hvr_default_skip_prob[3];
#endif
