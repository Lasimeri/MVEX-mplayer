#ifndef HVR_VP9_COEFF_H
#define HVR_VP9_COEFF_H
#include "vp9_bool.h"
#include <stdint.h>
#define HVR_VP9_COEFF_CONTEXTS 576
struct hvr_vp9_coeff_model {
  uint16_t probs[HVR_VP9_COEFF_CONTEXTS * 3];
  uint32_t more[HVR_VP9_COEFF_CONTEXTS][2];
  uint32_t tokens[HVR_VP9_COEFF_CONTEXTS][3];
};
void hvr_vp9_coeff_model_init(struct hvr_vp9_coeff_model *model);
void hvr_vp9_coeff_model_clear_counts(struct hvr_vp9_coeff_model *model);
void hvr_vp9_coeff_model_merge_counts(struct hvr_vp9_coeff_model *dst,
                                      const struct hvr_vp9_coeff_model *src);
void hvr_vp9_coeff_model_adapt(struct hvr_vp9_coeff_model *model,
                               int follows_keyframe);
int hvr_vp9_coefficients(struct hvr_vp9_bool *b, unsigned tx, unsigned plane,
                         unsigned inter, unsigned context, int32_t *coeff,
                         unsigned *eob, struct hvr_vp9_coeff_model *model);
int hvr_vp9_coefficients_type(struct hvr_vp9_bool *b, unsigned tx,
                         unsigned plane, unsigned inter, unsigned context,
                         unsigned type, int32_t *coeff, unsigned *eob,
                         struct hvr_vp9_coeff_model *model);
/* Decode a DCT_DCT coefficient block using unchanged default probabilities.
 * tx=0..3 => 4,8,16,32; context=0..2; plane and inter are 0 or 1. */
int hvr_vp9_default_coefficients(struct hvr_vp9_bool *b, unsigned tx,
                                 unsigned plane, unsigned inter,
                                 unsigned context, int32_t *coeff,
                                 unsigned *eob);
#endif
