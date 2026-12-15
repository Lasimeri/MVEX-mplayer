#ifndef MVEX_DECODERS_H
#define MVEX_DECODERS_H

#include <stdint.h>
#include <stddef.h>
#include "mvex_proto.h"
#include "mvex_kernels.h"

struct mvex_chunk_ref {
    uint64_t offset;
    uint32_t size;
    uint32_t pts_ms;
    uint32_t flags;
};

struct mvex_gop_span {
    uint32_t start_frame;
    uint32_t end_frame;
};

enum mvex_vcodec {
    MVEX_VCODEC_NONE = 0,
    MVEX_VCODEC_VP9  = 1,
    MVEX_VCODEC_HEVC = 2
};

enum mvex_acodec {
    MVEX_ACODEC_NONE = 0,
    MVEX_ACODEC_OPUS = 1,
    MVEX_ACODEC_DTS  = 2
};

struct mvex_media_ctx {
    /* Resident raw file stored in 12 GiB GDDR5 VRAM */
    uint8_t *file_data;
    uint64_t file_size;

    uint32_t fmt;               /* enum mvex_media_fmt */
    uint32_t vcodec;            /* enum mvex_vcodec */
    uint32_t acodec;            /* enum mvex_acodec */
    uint32_t bit_depth;         /* 8 or 10 */
    uint32_t has_video;
    uint32_t has_audio;
    uint32_t limited_range;     /* 0=BT601 full, 1=BT709 lim, 2=BT709 full, 3=BT601 lim */
    const uint8_t *v_extradata;
    uint32_t       v_extradata_size;

    /* Video stream info */
    uint32_t src_w;
    uint32_t src_h;
    uint32_t pad_w;             /* rounded up to multiple of 16 */
    uint32_t pad_h;             /* rounded up to multiple of 16 */
    uint32_t fps_num;
    uint32_t fps_den;
    uint32_t y4m_chroma;        /* 420, 422, 444 */
    struct mvex_chunk_ref *vframes;
    uint32_t num_vframes;
    uint32_t cap_vframes;
    struct mvex_gop_span  *gops;
    uint32_t num_gops;
    uint32_t cap_gops;

    /* Audio stream info */
    uint32_t audio_rate;
    uint32_t audio_ch;
    uint32_t audio_bits;
    uint32_t audio_is_float;
    struct mvex_chunk_ref *aframes; /* WebM Opus packet index in GDDR5 */
    uint32_t num_aframes;
    uint32_t cap_aframes;
    float   *pcm_l;             /* 64-byte aligned planar Left float32 in GDDR5 */
    float   *pcm_r;             /* 64-byte aligned planar Right float32 in GDDR5 */
    uint64_t total_audio_frames;

    /* Scratch buffers in GDDR5 for video decoding & MVEX post-processing */
    uint8_t  *y_plane;
    uint8_t  *u_plane;
    uint8_t  *v_plane;
    uint32_t *rgba_native;      /* pad_w * pad_h RGBA8888 */
    uint32_t *rgba_fx;          /* pad_w * pad_h RGBA8888 (post 3x3 FX) */
    uint32_t *rgba_scaled;      /* max 3840 * 2160 RGBA8888 */

    /* Pre-decoded GDDR5 RGBA frame cache */
    uint32_t  cache_cap;
    uint32_t *cache_frames;
    int64_t  *cache_tag;
    uint64_t  cache_fx_sig;
    uint32_t  cache_count;

    /* Telemetry counters */
    uint64_t mvex_ops_accum;
    uint64_t idct_blocks_accum;
    char     desc[128];
};

/* Container auto-detect + parser (demux_containers.c) */
int mvex_media_open(struct mvex_media_ctx *ctx, uint8_t *file_data, uint64_t file_size);

/* Decode video frame `frame_idx` into `ctx->rgba_native` */
int mvex_decode_video_frame(struct mvex_media_ctx *ctx, uint32_t frame_idx,
                            const struct mvex_video_fx_vec *fx,
                            uint64_t *out_mvex_ops, uint64_t *out_idct_blocks);

/* WebM EBML Demuxer (demux_webm.c) */
int mvex_webm_parse(struct mvex_media_ctx *ctx);

/* Decoupled 10 x 4-Core Parallel Team Async VP9 Decoder (dec_webm_vp9.c) */
void     mvex_vp9_boot_workers(void);
void     mvex_vp9_shutdown_workers(void);
int      mvex_vp9_init(struct mvex_media_ctx *ctx);
void     mvex_vp9_start(struct mvex_media_ctx *ctx);
void     mvex_vp9_stop(void);
void     mvex_vp9_set_playhead(struct mvex_media_ctx *ctx, uint32_t frame_idx);
int      mvex_vp9_wait_frame(uint32_t frame_idx, uint64_t timeout_us);
int      mvex_vp9_is_ready(uint32_t frame_idx);
uint32_t mvex_vp9_contiguous_ready(uint32_t from_frame, uint32_t max_check);
int      mvex_vp9_get_rgba(struct mvex_media_ctx *ctx, uint32_t frame_idx,
                           const struct mvex_video_fx_vec *fx, uint64_t *out_mvex_ops,
                           uint32_t *out_actual_frame);
uint32_t mvex_vp9_cached_frames(void);
uint32_t mvex_vp9_ring_slots(void);

/* 24 x 2-Core (4-Thread Pairing-B) Async HEVC Main & Main 10 Decoder (dec_mkv_hevc.c) */
void     mvex_hevc_boot_workers(void);
void     mvex_hevc_shutdown_workers(void);
int      mvex_hevc_init(struct mvex_media_ctx *ctx);
void     mvex_hevc_start(struct mvex_media_ctx *ctx);
void     mvex_hevc_stop(void);
void     mvex_hevc_set_playhead(struct mvex_media_ctx *ctx, uint32_t frame_idx);
int      mvex_hevc_wait_frame(uint32_t frame_idx, uint64_t timeout_us);
int      mvex_hevc_is_ready(uint32_t frame_idx);
uint32_t mvex_hevc_contiguous_ready(uint32_t from_frame, uint32_t max_check);
int      mvex_hevc_get_rgba(struct mvex_media_ctx *ctx, uint32_t frame_idx,
                            const struct mvex_video_fx_vec *fx, uint64_t *out_mvex_ops,
                            uint32_t *out_actual_frame);
int      mvex_hevc_stage_rgba_direct_nt(struct mvex_media_ctx *ctx, uint32_t frame_idx,
                                        const struct mvex_video_fx_vec *fx,
                                        uint32_t *dst_pcie_rgba, uint32_t dst_stride_px,
                                        uint64_t *out_mvex_ops, uint32_t *out_actual_frame,
                                        uint32_t *out_crc32);
uint32_t mvex_hevc_cached_frames(void);
uint32_t mvex_hevc_ring_slots(void);

/* From-scratch RFC 6716 Opus-CELT Fullband Stereo Decoder (dec_opus_celt.c) */
int  mvex_opus_celt_init(void);
void mvex_opus_celt_reset(void);
int  mvex_opus_celt_decode_packet(const uint8_t *pkt, uint32_t len,
                                  float *out_l, float *out_r);

/* From-scratch ETSI TS 102 114 DTS Coherent Acoustics Core Decoder (dec_dts.c) */
int  mvex_dts_init(void);
void mvex_dts_reset(void);
int  mvex_dts_decode_packet(const uint8_t *pkt, uint32_t len,
                            float *out_l, float *out_r, uint32_t *out_frames);

/* Standalone Baseline JPEG / MJPEG decoder (dec_mjpeg.c) */
int mvex_jpeg_probe(const uint8_t *data, size_t size, uint32_t *w, uint32_t *h);
int mvex_jpeg_decode_yuv(const uint8_t *data, size_t size,
                         uint8_t *y_out, uint8_t *u_out, uint8_t *v_out,
                         uint32_t pad_w, uint32_t pad_h,
                         uint32_t *out_w, uint32_t *out_h,
                         uint64_t *out_idct_blocks, uint64_t *out_mvex_ops);

/* Native from-scratch FLAC decoder (dec_flac.c) */
int mvex_flac_decode_all(struct mvex_media_ctx *ctx);

/* Generated Hann-windowed DFT tables (mvex_tables.c) */
extern const uint32_t mvex_dft_cos_u32[64 * 256];
extern const uint32_t mvex_dft_sin_u32[64 * 256];

#endif /* MVEX_DECODERS_H */
