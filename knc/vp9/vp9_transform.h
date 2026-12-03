#ifndef HVR_VP9_TRANSFORM_H
#define HVR_VP9_TRANSFORM_H
#include <stdint.h>
/* Lossless VP9 4x4 inverse WHT. Coefficients must be in [-32768,32767]. */
int hvr_vp9_inverse_wht4(const int32_t in[16], int32_t out[16]);
/* 8-bit VP9 4x4 inverse DCT, for valid 16-bit dequantized coefficients. */
int hvr_vp9_inverse_dct4(const int32_t in[16], int32_t out[16]);
/* 8-bit VP9 square inverse DCT, side 4, 8, 16 or 32. */
int hvr_vp9_inverse_dct(const int32_t *in, int32_t *out, unsigned side);
/* VP9 tx type: 0=DCT/DCT, 1=ADST/DCT, 2=DCT/ADST, 3=ADST/ADST. */
int hvr_vp9_inverse_transform(const int32_t *in, int32_t *out, unsigned side,
                              unsigned type);
#endif
