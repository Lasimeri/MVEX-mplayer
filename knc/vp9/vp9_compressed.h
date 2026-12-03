#ifndef HVR_VP9_COMPRESSED_H
#define HVR_VP9_COMPRESSED_H
#include <stddef.h>
#include <stdint.h>
/* Initial subset: keyframe header with no probability updates. Returns -2
 * when updates are present, -1 for invalid or truncated input. */
int hvr_vp9_key_no_updates(const uint8_t *data, size_t size, int lossless,
                           unsigned *tx_mode);
int hvr_vp9_inter_no_updates(const uint8_t *data, size_t size, int lossless,
                             int switchable, int high_precision,
                             int compound_allowed, unsigned *tx_mode,
                             unsigned *reference_mode);
#endif
