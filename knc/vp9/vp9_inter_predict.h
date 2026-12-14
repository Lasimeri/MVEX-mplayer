#ifndef HVR_VP9_INTER_PREDICT_H
#define HVR_VP9_INTER_PREDICT_H
#include <stddef.h>
#include <stdint.h>
extern __attribute__((visibility("hidden"))) const int16_t hvr_vp9_subpel[4][16][8];
extern __attribute__((visibility("hidden"))) const int32_t hvr_vp9_subpel_i32[4][16][8];
/* Unscaled, 8-bit single-reference prediction. Frame dimensions are visible
 * plane dimensions. Vector components are in eighth-luma-sample units;
 * sub is 0 for luma or 1 for 4:2:0 chroma. Input vectors must already be
 * clamped according to VP9 8.5.2.2. dst may not alias ref. */
int hvr_vp9_inter_predict(uint8_t *dst,size_t dst_stride,const uint8_t *ref,
 size_t ref_stride,unsigned frame_width,unsigned frame_height,unsigned x,
 unsigned y,unsigned width,unsigned height,int mv_row,int mv_col,unsigned sub,
 unsigned filter);
#endif
