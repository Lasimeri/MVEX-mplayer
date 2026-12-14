#ifndef HVR_VP9_BOOL_H
#define HVR_VP9_BOOL_H
#include <stddef.h>
#include <stdint.h>

struct hvr_vp9_bool {
  const uint8_t *data;
  size_t size, bit, pos;
  uint64_t val;
  int cnt;
  unsigned range;
  int failed;
};

int hvr_vp9_bool_init(struct hvr_vp9_bool *s, const uint8_t *data, size_t size);
int hvr_vp9_bool_read_fn(struct hvr_vp9_bool *s, unsigned probability, unsigned *out);
int hvr_vp9_tx_mode(struct hvr_vp9_bool *s, int lossless, unsigned *mode);

static inline void hvr_vp9_bool_refill(struct hvr_vp9_bool *s) {
  while (s->cnt <= 48 && s->pos < s->size) {
    s->val |= (uint64_t)s->data[s->pos++] << (48 - s->cnt);
    s->cnt += 8;
  }
}

/* Inlined 64-bit bit-buffered VP9 boolean decoder: zero division, zero per-bit loop */
static inline int hvr_vp9_bool_read(struct hvr_vp9_bool *s, unsigned p, unsigned *out) {
  if (__builtin_expect(!s || !out || p > 255U || s->failed, 0))
    return -1;
  unsigned range = s->range;
  unsigned split = 1U + (((range - 1U) * p) >> 8);
  uint64_t bigsplit = (uint64_t)split << 56;
  uint64_t val = s->val;
  unsigned bit = (val >= bigsplit);
  if (bit) {
    range -= split;
    val -= bigsplit;
  } else {
    range = split;
  }
  *out = bit;
  if (range < 128U) {
    unsigned shift = (unsigned)__builtin_clz(range) - 24U;
    if (__builtin_expect(s->bit + shift > s->size * 8U, 0)) {
      s->failed = 1;
      return -1;
    }
    range <<= shift;
    val <<= shift;
    s->bit += shift;
    s->cnt -= (int)shift;
    s->val = val;
    s->range = range;
    if (s->cnt < 8 && s->pos < s->size) {
      hvr_vp9_bool_refill(s);
    }
    return 0;
  }
  s->val = val;
  s->range = range;
  return 0;
}

#endif
