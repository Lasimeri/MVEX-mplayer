#ifndef MVEX_PROTO_H
#define MVEX_PROTO_H

#include <stdint.h>

/*
 * MVEX-mplayer Host <-> Intel Xeon Phi 7120A (KNC) Shared Memory Contract
 *
 * Host mapping: /dev/shm/phi-hostmem  at offset MVEX_SHM_OFFSET (1024 MiB)
 * Card mapping: /dev/phihost          at offset MVEX_SHM_OFFSET (1024 MiB)
 * Window size : MVEX_SHM_SIZE         (256 MiB: [1024, 1280) MiB)
 *
 * Strictly disjoint from:
 *   - phi-vpu-worker-mc: [0, 768) MiB
 *   - MVEX-OpticalFlow : [1792, 2047) MiB
 *
 * Every region and header is 64-byte cache-line aligned for 512-bit KNC MVEX
 * loads and non-globally-ordered streaming stores (vmovnrngoaps + sfence).
 * Zero scalar floats cross this ABI; all continuous controls use Q16.16 or
 * milli-units and are converted directly into ZMM lanes on the KNC card.
 */

#define MVEX_SHM_PATH_HOST   "/dev/shm/phi-hostmem"
#define MVEX_SHM_PATH_CARD   "/dev/phihost"
#define MVEX_SHM_OFFSET      (1024ULL << 20)
#define MVEX_SHM_SIZE        (256ULL << 20)

#define MVEX_MAGIC           0x4D5645584D504C31ULL /* "MVEXMPL1" */
#define MVEX_PROTO_VERSION   1U

/* Sub-region offsets inside the 256 MiB shared window */
#define MVEX_OFF_CTRL        0x00000000ULL          /*   64 KiB: control & telemetry */
#define MVEX_OFF_STAGE       0x00010000ULL          /*   31 MiB: raw file chunk staging */
#define MVEX_STAGE_CAP       (31ULL << 20)

#define MVEX_OFF_VIDEO_RING  0x02000000ULL          /*  144 MiB: 4 x 36 MiB RGBA8888 slots */
#define MVEX_VIDEO_SLOTS     4U
#define MVEX_VIDEO_SLOT_SIZE (36ULL << 20)          /* supports up to 3840x2160x4 + hdr */
#define MVEX_VIDEO_HDR_SIZE  64ULL

#define MVEX_OFF_AUDIO_RING  0x0B000000ULL          /*   32 MiB: 48 kHz stereo int16 PCM ring */
#define MVEX_AUDIO_RING_BYTES (32ULL << 20)         /* power of 2: 33,554,432 bytes */
#define MVEX_AUDIO_RING_MASK  (MVEX_AUDIO_RING_BYTES - 1ULL)
#define MVEX_AUDIO_OUT_RATE   48000U
#define MVEX_AUDIO_OUT_CH     2U

#define MVEX_VRAM_BUDGET_BYTES (4ULL << 30)         /* Hard 4.0 GiB GDDR5 VRAM cap */

/* Commands: Host -> KNC */
enum mvex_cmd_kind {
    MVEX_CMD_NONE        = 0,
    MVEX_CMD_LOAD_BEGIN  = 1, /* arg0 = total_file_bytes, arg1 = flags */
    MVEX_CMD_LOAD_CHUNK  = 2, /* arg0 = byte_offset, arg1 = byte_len (in STAGE) */
    MVEX_CMD_LOAD_COMMIT = 3, /* KNC parses container & builds index in GDDR5 */
    MVEX_CMD_PLAY        = 4,
    MVEX_CMD_PAUSE       = 5,
    MVEX_CMD_STOP        = 6,
    MVEX_CMD_SEEK_MS     = 7, /* arg0 = target_ms */
    MVEX_CMD_STEP_FRAME  = 8, /* arg0 = delta_frames (signed int64) */
    MVEX_CMD_SET_PARAMS  = 9, /* apply fx/audio/viewport params immediately */
    MVEX_CMD_SHUTDOWN    = 10
};

/* Media formats auto-detected purely on the KNC card */
enum mvex_media_fmt {
    MVEX_FMT_NONE      = 0,
    MVEX_FMT_AVI_MJPEG = 1,
    MVEX_FMT_Y4M       = 2,
    MVEX_FMT_WAV       = 3,
    MVEX_FMT_FLAC      = 4,
    MVEX_FMT_JPEG      = 5,
    MVEX_FMT_BMP       = 6,
    MVEX_FMT_PPM       = 7,
    MVEX_FMT_WEBM      = 8,
    MVEX_FMT_MKV       = 9
};

/* Player playback state reported by KNC */
enum mvex_play_state {
    MVEX_STATE_IDLE    = 0,
    MVEX_STATE_LOADING = 1,
    MVEX_STATE_READY   = 2,
    MVEX_STATE_PLAYING = 3,
    MVEX_STATE_PAUSED  = 4,
    MVEX_STATE_EOF       = 5,
    MVEX_STATE_ERROR     = 6,
    MVEX_STATE_BUFFERING = 7
};

/* MVEX 3x3 spatial post-FX mode executed in 512-bit ZMM */
enum mvex_fx_mode {
    MVEX_FX_NONE    = 0,
    MVEX_FX_SHARPEN = 1,
    MVEX_FX_EDGE    = 2,
    MVEX_FX_EMBOSS  = 3,
    MVEX_FX_NIGHT   = 4
};

#define MVEX_EQ_BANDS 8U

/* Real-time DSP & video controls (all integer milli-units, converted in ZMM) */
struct mvex_params {
    int32_t  volume_milli;      /* 0..2000 (1000 = 1.0x = 0 dB) */
    int32_t  mute;              /* 0 or 1 */
    int32_t  soft_clip;         /* 1 = MVEX vrsqrt23ps soft limiter */
    int32_t  eq_milli_db[MVEX_EQ_BANDS]; /* -12000..+12000 (-12..+12 dB) */
    int32_t  brightness_milli;  /* -1000..+1000 (0 = neutral) */
    int32_t  contrast_milli;    /* 100..3000 (1000 = 1.0x) */
    int32_t  saturation_milli;  /* 0..3000 (1000 = 1.0x) */
    int32_t  gamma_milli;       /* 200..3000 (1000 = 1.0 = linear) */
    uint32_t fx_mode;           /* enum mvex_fx_mode */
    uint32_t target_w;          /* 0 = native width, else MVEX gather-scale */
    uint32_t target_h;          /* 0 = native height */
    uint32_t loop_enable;       /* 0 or 1 */
    uint32_t viz_w;             /* visualizer width for audio-only (def 1280) */
    uint32_t viz_h;             /* visualizer height for audio-only (def 720) */
    uint32_t pad[2];
};

/* Per-slot 64-byte video frame header inside MVEX_OFF_VIDEO_RING */
struct mvex_video_slot_hdr {
    uint64_t seq;               /* monotonically increasing frame sequence */
    uint64_t frame_idx;         /* 0-based media frame index */
    uint64_t pts_us;            /* presentation timestamp in microseconds */
    uint32_t width;             /* pixel width */
    uint32_t height;            /* pixel height */
    uint32_t stride;            /* row stride in bytes (always multiple of 64) */
    uint32_t crc32_mvex;        /* 512-bit MVEX hash over RGBA payload */
    uint64_t decode_us;         /* KNC decode + color + FX time in us */
    uint64_t mvex_ops_frame;    /* 512-bit ZMM vector ops used for this frame */
    uint64_t reserved;
};

/* Main 64-byte aligned control + telemetry header at MVEX_OFF_CTRL */
struct mvex_shm_hdr {
    /* Cache line 0: identity & liveness */
    uint64_t magic;
    uint32_t version;
    uint32_t card_pid;
    uint64_t card_heartbeat;    /* incremented by KNC main loop */
    uint32_t card_ready;        /* 1 once KNC engine is online */
    uint32_t active_threads;    /* KNC worker threads running */
    uint32_t isa_x87_count;     /* audited at build time (must be 0) */
    uint32_t isa_illegal_count; /* audited at build time (must be 0) */
    uint64_t vram_budget_bytes; /* 12 GiB */
    uint64_t vram_used_bytes;   /* live GDDR5 allocation on KNC */
    uint64_t reserved0;

    /* Cache line 1: Host -> KNC command channel */
    uint64_t cmd_seq;           /* host increments AFTER filling cmd fields */
    uint32_t cmd_kind;          /* enum mvex_cmd_kind */
    uint32_t cmd_flags;
    uint64_t cmd_arg0;
    uint64_t cmd_arg1;
    uint64_t cmd_ack_seq;       /* KNC sets = cmd_seq when command completes */
    int32_t  cmd_status;        /* 0 = OK, negative = -errno / error code */
    uint32_t play_state;        /* enum mvex_play_state */
    uint64_t reserved1[2];

    /* Cache line 2-3: Stream metadata populated purely by KNC */
    uint32_t media_fmt;         /* enum mvex_media_fmt */
    uint32_t has_video;
    uint32_t has_audio;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t out_w;
    uint32_t out_h;
    uint32_t fps_num;
    uint32_t fps_den;
    uint32_t audio_src_rate;
    uint32_t audio_src_ch;
    uint32_t audio_src_bits;
    uint64_t total_frames;
    uint64_t cur_frame;
    uint64_t total_duration_ms;
    uint64_t cur_pos_ms;
    uint64_t total_audio_samples;
    uint64_t cur_audio_sample;

    /* Cache line 4-5: Ring indices & real-time KNC performance telemetry */
    uint64_t video_latest_seq;      /* latest completed video frame seq */
    uint32_t video_latest_slot;     /* slot index 0..MVEX_VIDEO_SLOTS-1 */
    uint32_t avg_fps_x100;          /* measured playback FPS * 100 */
    uint64_t audio_write_byte;      /* monotonic byte offset written by KNC */
    uint64_t audio_read_byte;       /* monotonic byte offset consumed by Host */
    uint64_t last_video_us;
    uint64_t last_audio_us;
    uint64_t mvex_vec_ops_total;    /* cumulative 512-bit ZMM ops on KNC */
    uint64_t mvex_idct_blocks_total;
    uint64_t mvex_pixels_total;
    uint64_t mvex_audio_samples_total;
    uint64_t card_file_bytes;       /* raw media bytes loaded in GDDR5 */
    uint32_t vram_cached_frames;    /* decoded RGBA frames resident in GDDR5 */
    uint32_t last_err_code;

    /* Real-time params (Host writes, KNC reads on CMD_SET_PARAMS / every frame) */
    struct mvex_params params;

    /* Live MVEX-computed Audio Telemetry (updated by KNC MVEX FFT/VU kernels) */
    int32_t  vu_peak_l_milli;       /* 0..1000 linear peak */
    int32_t  vu_peak_r_milli;       /* 0..1000 linear peak */
    int32_t  vu_rms_l_milli;
    int32_t  vu_rms_r_milli;
    uint16_t spectrum_bins[64];     /* 64 FFT bands scaled 0..1000 */
    int16_t  waveform_l[128];       /* 128 oscilloscope samples L */
    int16_t  waveform_r[128];       /* 128 oscilloscope samples R */
    char     status_text[128];      /* ASCII status/format string from KNC */
};

#endif /* MVEX_PROTO_H */
