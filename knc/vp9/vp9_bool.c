#include "vp9_bool.h"

int hvr_vp9_bool_read_fn(struct hvr_vp9_bool *s, unsigned p, unsigned *out) {
  return hvr_vp9_bool_read(s, p, out);
}

int hvr_vp9_bool_init(struct hvr_vp9_bool *s, const uint8_t *d, size_t n) {
  if (!s || !d || !n || n > SIZE_MAX / 8)
    return -1;
  s->data   = d;
  s->size   = n;
  s->bit    = 8;
  s->pos    = 1;
  s->val    = (uint64_t)d[0] << 56;
  s->cnt    = 0;
  s->range  = 255U;
  s->failed = 0;
  hvr_vp9_bool_refill(s);
  unsigned marker;
  if (hvr_vp9_bool_read(s, 128, &marker) || marker) {
    s->failed = 1;
    return -1;
  }
  return 0;
}

int hvr_vp9_tx_mode(struct hvr_vp9_bool *s, int lossless, unsigned *mode) {
  if (!s || !mode || s->failed)
    return -1;
  if (lossless) {
    *mode = 0;
    return 0;
  }
  unsigned a, b;
  if (hvr_vp9_bool_read(s, 128, &a) || hvr_vp9_bool_read(s, 128, &b))
    return -1;
  *mode = (a << 1) | b;
  if (*mode == 3) {
    if (hvr_vp9_bool_read(s, 128, &a))
      return -1;
    *mode += a;
  }
  return 0;
}
