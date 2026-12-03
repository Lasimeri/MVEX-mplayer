#ifndef HVR_VP9_INTRA_H
#define HVR_VP9_INTRA_H
#include <stddef.h>
#include <stdint.h>
enum hvr_vp9_intra_mode {
  HVR_DC,
  HVR_VERTICAL,
  HVR_HORIZONTAL,
  HVR_TRUE_MOTION,
  HVR_D45,
  HVR_D63,
  HVR_D117,
  HVR_D135,
  HVR_D153,
  HVR_D207
};
/* Prepare the VP9 above row, including its conditional right extension. */
void hvr_vp9_intra_above(uint8_t *above,unsigned side,const uint8_t *row,
                         unsigned x,unsigned maxx,int have_above,
                         int not_on_right,unsigned tx);
/* 8-bit prediction for a 4, 8, 16 or 32 square. Above contains 2*n and left
 * contains n already-prepared samples; top_left is the prepared above-left
 * sample. */
int hvr_vp9_intra(uint8_t *dst, size_t stride, unsigned n,
                  enum hvr_vp9_intra_mode mode, const uint8_t *above,
                  const uint8_t *left, uint8_t top_left, int have_above,
                  int have_left);
struct hvr_vp9_bool;
/* Decode an intra mode from the nine node probabilities for this context. */
int hvr_vp9_intra_mode_read(struct hvr_vp9_bool *b,
                            const uint8_t probabilities[9],
                            enum hvr_vp9_intra_mode *mode);
#endif
