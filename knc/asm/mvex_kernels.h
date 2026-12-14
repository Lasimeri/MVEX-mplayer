#ifndef MVEX_KERNELS_H
#define MVEX_KERNELS_H

#include <stdint.h>
#include <stddef.h>

/*
 * Pure 512-bit Knights Corner MVEX-ASM kernel ABI.
 * Zero scalar floating-point arguments cross the C <-> ASM boundary;
 * continuous parameters live in 64-byte aligned structs populated via integer/MVEX.
 */

/* Video color + FX parameters (all floats stored as IEEE-754 bit patterns or
 * computed inside ZMM by mvex_prepare_video_fx from integer milli-units) */
struct mvex_video_fx_vec {
    float y_bias;       /* 0.0 for full-range JPEG, -16.0 for BT.709/601 limited */
    float y_scale;      /* 1.0 for JPEG, 1.16438356 for limited */
    float cr_r;         /* 1.402 (BT.601 full) or 1.79274 (BT.709 limited) */
    float cb_g;         /* -0.344136 or -0.21325 */
    float cr_g;         /* -0.714136 or -0.53291 */
    float cb_b;         /* 1.772 or 2.11240 */
    float brightness;   /* -1.0 .. +1.0 scaled to -255..+255 */
    float contrast;     /* 0.1 .. 3.0 */
    float saturation;   /* 0.0 .. 3.0 */
    float gamma;        /* 0.2 .. 3.0 (1.0 = bypass) */
    uint32_t do_gamma;  /* 1 if gamma != 1.0 */
    uint32_t pad[5];
} __attribute__((aligned(64)));

/* 8-band stereo biquad filter bank packed into 16-lane ZMM layout:
 * lane 2*b = Left band b, lane 2*b+1 = Right band b (b = 0..7) */
struct mvex_eq_state {
    float b0[16];
    float b1[16];
    float b2[16];
    float a1[16];
    float a2[16];
    float z1[16];
    float z2[16];
    float band_gain[16]; /* gain_linear - 1.0 per band (0.0 = flat bypass) */
    float master_gain;   /* linear master gain (0.0 if muted) */
    uint32_t soft_clip;  /* 1 = KNC vrsqrt23ps soft clipper */
    uint32_t eq_active;  /* 1 if any band_gain != 0 */
    uint32_t pad[13];
} __attribute__((aligned(64)));

/* ---- mvex_mem.S ---- */
void     mvex_memset_zero(void *dst, size_t bytes);
void     mvex_memcpy_aligned(void *dst, const void *src, size_t bytes);
void     mvex_memcpy_nt(void *dst, const void *src, size_t bytes);
uint32_t mvex_hash_rgba(const uint32_t *rgba, size_t num_pixels);

/* ---- mvex_idct.S ---- */
/* 16-block simultaneous 8x8 2D Inverse DCT (SOA layout: 64*16 int32 -> 64*16 uint8) */
void mvex_idct_16x8x8_soa(const int32_t *coeff_soa_64x16, uint8_t *out_soa_64x16);

/* ---- mvex_video.S ---- */
/* Convert milli-unit integer params -> float struct strictly inside ZMM (zero x87!) */
void mvex_prepare_video_fx(const int32_t *milli_params_4, uint32_t limited_range,
                           struct mvex_video_fx_vec *out_fx);

/* Convert one full row (width must be padded multiple of 16) of Y,U,V uint8 -> RGBA8888 */
void mvex_yuv_row_to_rgba(const uint8_t *y_row, const uint8_t *u_row, const uint8_t *v_row,
                          uint32_t *dst_rgba, uint32_t width,
                          const struct mvex_video_fx_vec *fx);

/* Direct YUV420 -> RGBA8888: loads 16 Y bytes and 8 U/8 V bytes, hardware-doubles chroma via vpermd! */
void mvex_yuv420_row_to_rgba(const uint8_t *y_row, const uint8_t *u_row, const uint8_t *v_row,
                             uint32_t *dst_rgba, uint32_t width,
                             const struct mvex_video_fx_vec *fx);

/* 512-bit MVEX 2D Bilinear [3/4, 1/4] x [3/4, 1/4] YUV420 -> RGBA8888 (zero-spill sliding ZMM window!) */
void mvex_yuv420_row_to_rgba_bilinear(const uint8_t *y_row,
                                      const uint8_t *u_pri, const uint8_t *u_sec,
                                      const uint8_t *v_pri, const uint8_t *v_sec,
                                      uint32_t *dst_rgba, uint32_t width,
                                      const struct mvex_video_fx_vec *fx);

/* 512-bit MVEX vgatherdps bilinear scaler for one output row */
void mvex_bilinear_scale_row(const uint32_t *src_rgba, uint32_t src_w, uint32_t src_h,
                             uint32_t *dst_rgba, uint32_t dst_w,
                             uint32_t y_q16, uint32_t x_step_q16);

/* 512-bit MVEX 3x3 spatial post-FX (1=sharpen, 2=edge, 3=emboss, 4=night-vision) */
void mvex_conv3x3_fx_row(const uint32_t *row_prev, const uint32_t *row_cur,
                         const uint32_t *row_next, uint32_t *dst_rgba,
                         uint32_t width, uint32_t fx_mode);

/* 512-bit MVEX audio visualizer row renderer (64 uint32 spectrum bars + 128 int32 wave, 4B aligned gathers) */
void mvex_render_viz_row(uint32_t *dst_rgba, uint32_t width, uint32_t row, uint32_t height,
                         const uint32_t *spec64_u32, const int32_t *wave128_i32, uint32_t tick);

/* ---- mvex_celt.S (Opus CELT 512-bit MVEX DSP) ---- */
/* Normalize 16*n floats to unit energy * gain (using KNC vrsqrt23ps + vexp223ps!) */
void mvex_celt_band_denorm(float *spec, uint32_t start, uint32_t len, int32_t energy_q8);
/* 512-bit MVEX IMDCT (480-bin -> 960-sample or 60-bin -> 120-sample) + Vorbis window overlap-add */
void mvex_celt_imdct_oa(const float *X, uint32_t N2, const float *cos_mat,
                        const float *win, float *overlap, float *out, uint32_t stride);
/* 512-bit MVEX stereo mid-side merge: L = c*M + s*S, R = c*M - s*S (using Q15 cos/sin -> ZMM) */
void mvex_celt_stereo_ms(float *mid, float *side, uint32_t len, int32_t c_q15, int32_t s_q15);

/* ---- mvex_audio.S ---- */
void mvex_pcm_u8_to_f32(const uint8_t *src, float *dst, uint32_t count);
void mvex_pcm_s16_to_f32(const int16_t *src, float *dst, uint32_t count);
void mvex_pcm_s32_to_f32(const int32_t *src, float *dst, uint32_t count);

/* Compute 8-band EQ gains & master gain from integer milli-dB strictly in ZMM */
void mvex_prepare_audio_eq(const int32_t *eq_milli_db_8, int32_t vol_milli,
                           int32_t mute, int32_t soft_clip,
                           struct mvex_eq_state *st);

/* 512-bit MVEX vgatherdps stereo linear resampler */
void mvex_audio_resample_stereo(const float *in_l, const float *in_r, uint32_t in_frames,
                                float *out_l, float *out_r, uint32_t out_frames,
                                uint64_t pos_q16, uint64_t step_q16);

/* 512-bit MVEX 8-band parallel stereo EQ + master gain + vrsqrt23ps soft clip -> int16 stereo */
void mvex_audio_eq8_gain_clip(const float *in_l, const float *in_r,
                              int16_t *out_interleaved, uint32_t frames,
                              struct mvex_eq_state *st);

/* 512-bit MVEX FLAC stereo channel decorrelation (1=LS, 2=RS, 3=MS) */
void mvex_flac_decorrelate(int32_t *ch0, int32_t *ch1, uint32_t count, uint32_t mode);

/* 512-bit MVEX 256-point spectrum analyzer (64 bands + VU peak/RMS) */
void mvex_spectrum256(const float *pcm_mono256, const float *cos_tbl, const float *sin_tbl,
                      uint16_t *spec64_out, int32_t *vu_peak_rms_out);

#endif /* MVEX_KERNELS_H */
