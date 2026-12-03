#include "vp9_token.h"
static const signed char tree[20] = {-1, 2,  -2, 4,  6,  10, -3, 8,  -4,  -5,
                                     12, 14, -6, -7, 16, 18, -8, -9, -10, -11};
static const unsigned char extra[11] = {0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 14};
static const unsigned short base[11] = {0, 1, 2, 3, 4, 5, 7, 11, 19, 35, 67};
static const unsigned char cat[6][14] = {
    {159},
    {165, 145},
    {173, 148, 140},
    {176, 155, 140, 135},
    {180, 157, 141, 134, 130},
    {254, 254, 254, 252, 249, 243, 230, 196, 177, 153, 140, 133, 130, 129}};
int hvr_vp9_token(struct hvr_vp9_bool *b, const uint8_t p[10], unsigned depth,
                  int *out, unsigned *token) {
  if (!b || !p || !out || !token || (depth != 8 && depth != 10 && depth != 12))
    return -1;
  unsigned node = 0, bit;
  int next;
  for (;;) {
    if (!p[node / 2] || hvr_vp9_bool_read(b, p[node / 2], &bit))
      return -1;
    next = tree[node + bit];
    if (next < 0)
      break;
    node = (unsigned)next;
  }
  unsigned t = (unsigned)(-next - 1), value = base[t];
  *token = t;
  if (t == 0) {
    *out = 0;
    return 0;
  }
  if (t == 10)
    for (unsigned i = 0; i < depth - 8; i++) {
      if (hvr_vp9_bool_read(b, 255, &bit))
        return -1;
      value += bit << (5 + depth - i);
    }
  if (t >= 5)
    for (unsigned i = 0; i < extra[t]; i++) {
      if (hvr_vp9_bool_read(b, cat[t - 5][i], &bit))
        return -1;
      value += bit << (extra[t] - i - 1);
    }
  if (hvr_vp9_bool_read(b, 128, &bit))
    return -1;
  *out = bit ? -(int)value : (int)value;
  return 0;
}
