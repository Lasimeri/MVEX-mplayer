#ifndef HVR_VP9_FIRST_BLOCK_H
#define HVR_VP9_FIRST_BLOCK_H
#include "vp9.h"
#include "vp9_bool.h"
#include "vp9_intra.h"
struct hvr_vp9_first_block {
  unsigned skip, tx_size;
  struct hvr_vp9_bool decoder;
  enum hvr_vp9_intra_mode y_mode, uv_mode;
};
/* Initial 64x64 keyframe block only; requires no segmentation or updates.
 * Returns -2 for a non-64x64 initial partition. Not a complete decoder. */
int hvr_vp9_first_block(const uint8_t *tile, size_t size,
                        const struct hvr_vp9_key_header *header,
                        unsigned tx_mode, struct hvr_vp9_first_block *out);
#endif
