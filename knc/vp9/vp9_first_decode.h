#ifndef HVR_VP9_FIRST_DECODE_H
#define HVR_VP9_FIRST_DECODE_H
#include "vp9_first_block.h"
/* Decodes the first 64x64 profile-0 keyframe block for the specific supported
 * case: DC prediction, 32x32 transforms, no segmentation or prob updates.
 * Caller must enforce unchanged default coefficient probabilities. */
int hvr_vp9_first_decode(struct hvr_vp9_first_block *block,
                         const struct hvr_vp9_key_header *header, uint8_t *y,
                         uint8_t *u, uint8_t *v);
#endif
