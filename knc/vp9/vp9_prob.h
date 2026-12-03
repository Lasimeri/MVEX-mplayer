#ifndef HVR_VP9_PROB_H
#define HVR_VP9_PROB_H
#include <stdint.h>
struct hvr_vp9_branch { uint16_t p; uint32_t count[2]; };
struct hvr_vp9_noncoef_model {
  struct hvr_vp9_branch skip[3], is_inter[4], tx[4][2][3];
  struct hvr_vp9_branch single_ref[5][2], comp_mode[5], comp_ref[5];
  struct hvr_vp9_branch inter_mode[7][3], filter[4][2], partition[16][3];
  struct hvr_vp9_branch intra_mode[4][9], uv_mode[10][9];
  struct hvr_vp9_branch mv_joint[3];
  struct hvr_vp9_branch mv_sign[2], mv_class[2][10], mv_class0_bit[2];
  struct hvr_vp9_branch mv_bits[2][10], mv_class0_fr[2][2][3], mv_fr[2][3];
  struct hvr_vp9_branch mv_class0_hp[2], mv_hp[2];
  uint32_t partition_symbols[16][4];
};
void hvr_vp9_noncoef_init(struct hvr_vp9_noncoef_model *model);
void hvr_vp9_noncoef_clear_counts(struct hvr_vp9_noncoef_model *model);
void hvr_vp9_noncoef_merge_counts(struct hvr_vp9_noncoef_model *dst,
                                  const struct hvr_vp9_noncoef_model *src);
void hvr_vp9_noncoef_adapt(struct hvr_vp9_noncoef_model *model, int allow_high_precision);
#endif
