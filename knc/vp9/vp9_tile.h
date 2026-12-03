#ifndef HVR_VP9_TILE_H
#define HVR_VP9_TILE_H
#include "vp9.h"
#include <stddef.h>
#include <stdint.h>
struct hvr_vp9_tile_result {
  unsigned complete_blocks, reason, x, y, detail;
  int status;
};
/* Experimental keyframe tile subset. Output planes have padded strides and
 * heights. Stops on unsupported partitions/modes; never reports a partial
 * tile as a decoded frame. 8-bit 4:2:0, no segmentation/probability updates. */
int hvr_vp9_key_tile_dc(const uint8_t *tile, size_t tile_bytes,
                        const struct hvr_vp9_key_header *h, unsigned tx_mode,
                        unsigned x0, unsigned x1, uint8_t *planes[3],
                        size_t strides[3], struct hvr_vp9_tile_result *result);
#endif
