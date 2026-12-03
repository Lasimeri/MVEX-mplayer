#ifndef HVR_VP9_KEYTILE_H
#define HVR_VP9_KEYTILE_H
#include "vp9.h"
#include <stddef.h>
#include <stdint.h>
struct hvr_vp9_coeff_model;
struct hvr_vp9_motion_grid;
struct hvr_keytile_result {
  unsigned blocks, superblocks, reason, x, y, detail;
};
/* 8-bit 4:2:0 keyframe subset: default probabilities, no segmentation,
 * intra DC blocks >=8x8, DCT transforms. Planes require stride and height
 * padded to 64 pixels (32 for chroma). Fails explicitly on other syntax. */
int hvr_vp9_keytile(const uint8_t *data, size_t size,
                    const struct hvr_vp9_key_header *header, unsigned tx_mode,
                    unsigned x0, unsigned x1, uint8_t *planes[3],
                    const size_t strides[3], struct hvr_keytile_result *result);
int hvr_vp9_keytile_model(const uint8_t *data, size_t size,
                    const struct hvr_vp9_key_header *header, unsigned tx_mode,
                    unsigned x0, unsigned x1, uint8_t *planes[3],
                    const size_t strides[3], struct hvr_keytile_result *result,
                    struct hvr_vp9_coeff_model *model,
                    struct hvr_vp9_motion_grid *filter_grid);
#endif
