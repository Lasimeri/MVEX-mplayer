#ifndef HVR_VP9_INTERTILE_H
#define HVR_VP9_INTERTILE_H
#include "vp9.h"
#include <stddef.h>
#include <stdint.h>
struct hvr_vp9_coeff_model;
struct hvr_vp9_noncoef_model;
struct hvr_vp9_motion_cell {
  int16_t row[2], col[2];
  uint8_t ref[2], mode, valid;
  uint8_t block_width, block_height, tx_size, skip;
};
struct hvr_vp9_motion_grid {
  struct hvr_vp9_motion_cell *cells;
  unsigned width, height;
};
struct hvr_intertile_result {
  unsigned blocks, superblocks, reason, x, y, detail;
};
/* Interframe subset: no segmentation, blocks >=8x8, integer/subpixel motion
 * and single or compound references. The model interface carries adapted
 * probabilities and the previous motion grid. Reference and output planes
 * must be distinct and padded to 64 pixels (32 for chroma). */
int hvr_vp9_intertile(const uint8_t *data, size_t size,
                    const struct hvr_vp9_inter_header *header, unsigned tx_mode,
                    unsigned x0, unsigned x1, uint8_t *planes[3],
                    const uint8_t *reference[3], const size_t strides[3],
                    struct hvr_intertile_result *result);
int hvr_vp9_intertile_model(const uint8_t *data, size_t size,
                    const struct hvr_vp9_inter_header *header, unsigned tx_mode,
                    unsigned x0, unsigned x1, uint8_t *planes[3],
                    const uint8_t *references[3][3], const size_t strides[3],
                    struct hvr_intertile_result *result,
                    struct hvr_vp9_coeff_model *model,
                    struct hvr_vp9_noncoef_model *noncoef,
                    unsigned reference_mode,
                    struct hvr_vp9_motion_grid *current_motion,
                    const struct hvr_vp9_motion_grid *previous_motion);
#endif
