#include "vp9_bool.h"
int hvr_vp9_bool_read(struct hvr_vp9_bool *s, unsigned p, unsigned *out) {
  if (!s || !out || p > 255 || s->failed)
    return -1;
  unsigned split = 1 + (((s->range - 1) * p) >> 8);
  if (s->value < split) {
    s->range = split;
    *out = 0;
  } else {
    s->range -= split;
    s->value -= split;
    *out = 1;
  }
  while (s->range < 128) {
    if (s->bit >= s->size * 8) {
      s->failed = 1;
      return -1;
    }
    unsigned next = (s->data[s->bit / 8] >> (7 - (s->bit % 8))) & 1;
    s->bit++;
    s->range <<= 1;
    s->value = (s->value << 1) | next;
  }
  return 0;
}
int hvr_vp9_bool_init(struct hvr_vp9_bool *s, const uint8_t *d, size_t n) {
  if (!s || !d || !n || n > SIZE_MAX / 8)
    return -1;
  *s = (struct hvr_vp9_bool){d, n, 8, d[0], 255, 0};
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
