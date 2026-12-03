#ifndef HVR_VP9_FIRST_INTER_H
#define HVR_VP9_FIRST_INTER_H
#include "vp9.h"
#include "vp9_bool.h"
struct hvr_vp9_first_inter {
  unsigned skip, tx_size, reference, mode, filter;
  struct hvr_vp9_bool decoder;
};
/* First 64x64 inter block only with default probabilities, no segmentation,
 * single references and no adjacent blocks. Mode 0=zero,1=nearest,2=near,3=new.
 */
int hvr_vp9_first_inter(const uint8_t *tile, size_t size,
                        const struct hvr_vp9_inter_header *header,
                        unsigned tx_mode, unsigned ref_mode,
                        struct hvr_vp9_first_inter *out);
/* Residual for the supported first 64x64 zero-motion block, in raster order.
 * Caller must establish that coefficient probabilities are unchanged. */
int hvr_vp9_first_inter_residual(struct hvr_vp9_first_inter *block,
                                 const struct hvr_vp9_inter_header *header,
                                 int32_t *y, int32_t *u, int32_t *v,
                                 unsigned *nonzero_blocks);
#endif
