#include "vp9_intra.h"
void hvr_vp9_intra_above(uint8_t *above,unsigned side,const uint8_t *row,
                         unsigned x,unsigned maxx,int have_above,
                         int not_on_right,unsigned tx){
 for(unsigned i=0;i<side;i++)above[i]=have_above?row[x+i<maxx?x+i:maxx-1]:127;
 for(unsigned i=side;i<2*side;i++)above[i]=have_above&&not_on_right&&!tx?row[x+i<maxx?x+i:maxx-1]:above[side-1];
}
int hvr_vp9_intra(uint8_t *dst, size_t stride, unsigned n,
                  enum hvr_vp9_intra_mode mode, const uint8_t *above,
                  const uint8_t *left, uint8_t top_left, int have_above,
                  int have_left) {
  if (!dst || !above || !left || stride < n ||
      (n != 4 && n != 8 && n != 16 && n != 32) || mode > HVR_D207 || mode < 0)
    return -1;
  if (mode >= HVR_D45) {
#define P(y, x) dst[(size_t)(y) * stride + (x)]
#define A(x) ((x) < 0 ? top_left : above[(x)])
#define R2(a, b) (((unsigned)(a) + (b) + 1) / 2)
#define R3(a, b, c) (((unsigned)(a) + 2 * (b) + (c) + 2) / 4)
    if (mode == HVR_D45 || mode == HVR_D63) {
      for (unsigned y = 0; y < n; y++)
        for (unsigned x = 0; x < n; x++) {
          unsigned i = (mode == HVR_D45 ? y : y / 2) + x;
          if (mode == HVR_D45 && i + 2 >= 2 * n)
            P(y, x) = above[2 * n - 1];
          else if (mode == HVR_D63 && !(y & 1))
            P(y, x) = R2(above[i], above[i + 1]);
          else
            P(y, x) = R3(above[i], above[i + 1], above[i + 2]);
        }
    } else if (mode == HVR_D207) {
      for (unsigned x = 0; x < n; x++)
        P(n - 1, x) = left[n - 1];
      for (unsigned y = 0; y < n - 1; y++)
        P(y, 0) = R2(left[y], left[y + 1]);
      for (unsigned y = 0; y < n - 2; y++)
        P(y, 1) = R3(left[y], left[y + 1], left[y + 2]);
      P(n - 2, 1) = (left[n - 2] + 3 * left[n - 1] + 2) / 4;
      for (int y = (int)n - 2; y >= 0; y--)
        for (unsigned x = 2; x < n; x++)
          P(y, x) = P(y + 1, x - 2);
    } else if (mode == HVR_D117) {
      for (unsigned x = 0; x < n; x++)
        P(0, x) = R2(A((int)x - 1), above[x]);
      P(1, 0) = R3(left[0], top_left, above[0]);
      for (unsigned x = 1; x < n; x++)
        P(1, x) = R3(A((int)x - 2), above[x - 1], above[x]);
      P(2, 0) = R3(top_left, left[0], left[1]);
      for (unsigned y = 3; y < n; y++)
        P(y, 0) = R3(left[y - 3], left[y - 2], left[y - 1]);
      for (unsigned y = 2; y < n; y++)
        for (unsigned x = 1; x < n; x++)
          P(y, x) = P(y - 2, x - 1);
    } else if (mode == HVR_D135) {
      P(0, 0) = R3(left[0], top_left, above[0]);
      for (unsigned x = 1; x < n; x++)
        P(0, x) = R3(A((int)x - 2), above[x - 1], above[x]);
      P(1, 0) = R3(top_left, left[0], left[1]);
      for (unsigned y = 2; y < n; y++)
        P(y, 0) = R3(left[y - 2], left[y - 1], left[y]);
      for (unsigned y = 1; y < n; y++)
        for (unsigned x = 1; x < n; x++)
          P(y, x) = P(y - 1, x - 1);
    } else {
      P(0, 0) = R2(left[0], top_left);
      for (unsigned y = 1; y < n; y++)
        P(y, 0) = R2(left[y - 1], left[y]);
      P(0, 1) = R3(left[0], top_left, above[0]);
      P(1, 1) = R3(top_left, left[0], left[1]);
      for (unsigned y = 2; y < n; y++)
        P(y, 1) = R3(left[y - 2], left[y - 1], left[y]);
      for (unsigned x = 2; x < n; x++)
        P(0, x) = R3(A((int)x - 3), above[x - 2], above[x - 1]);
      for (unsigned y = 1; y < n; y++)
        for (unsigned x = 2; x < n; x++)
          P(y, x) = P(y - 1, x - 2);
    }
#undef P
#undef A
#undef R2
#undef R3
    return 0;
  }
  unsigned dc = 128;
  if (mode == HVR_DC && (have_above || have_left)) {
    unsigned sum = 0, count = 0;
    for (unsigned i = 0; i < n; i++) {
      if (have_above) {
        sum += above[i];
        count++;
      }
      if (have_left) {
        sum += left[i];
        count++;
      }
    }
    dc = (sum + count / 2) / count;
  }
  for (unsigned y = 0; y < n; y++)
    for (unsigned x = 0; x < n; x++) {
      unsigned value;
      if (mode == HVR_DC)
        value = dc;
      else if (mode == HVR_VERTICAL)
        value = above[x];
      else if (mode == HVR_HORIZONTAL)
        value = left[y];
      else {
        int v = (int)above[x] + left[y] - top_left;
        value = v < 0 ? 0 : v > 255 ? 255 : (unsigned)v;
      }
      dst[(size_t)y * stride + x] = (uint8_t)value;
    }
  return 0;
}
