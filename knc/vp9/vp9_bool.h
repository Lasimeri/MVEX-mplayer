#ifndef HVR_VP9_BOOL_H
#define HVR_VP9_BOOL_H
#include <stddef.h>
#include <stdint.h>
struct hvr_vp9_bool {
  const uint8_t *data;
  size_t size, bit;
  unsigned value, range;
  int failed;
};
int hvr_vp9_bool_init(struct hvr_vp9_bool *s, const uint8_t *data, size_t size);
int hvr_vp9_bool_read(struct hvr_vp9_bool *s, unsigned probability,
                      unsigned *out);
/* Read tx_mode from an initialized compressed-header Boolean decoder. */
int hvr_vp9_tx_mode(struct hvr_vp9_bool *s, int lossless, unsigned *mode);
#endif
