#ifndef HVR_VP9_MV_H
#define HVR_VP9_MV_H
#include "vp9_bool.h"
#include "vp9_prob.h"
/* Decode a NEWMV difference in 1/8 luma-sample units. The caller supplies
 * UseHp from the reference vector and must perform MV prediction separately. */
int hvr_vp9_mv_difference(struct hvr_vp9_bool *decoder,
                          struct hvr_vp9_noncoef_model *model, int use_hp,
                          int *row, int *column);
#endif
