//! Exact binary mirror of `common/mvex_proto.h`.
//! Zero media decoding, zero audio DSP, zero pixel math on the host CPU.

pub const MVEX_SHM_PATH_HOST: &str = "/dev/shm/phi-hostmem";
pub const MVEX_SHM_OFFSET: u64 = 1024 << 20;
pub const MVEX_SHM_SIZE: usize = 256 << 20;

pub const MVEX_MAGIC: u64 = 0x4D5645584D504C31; // "MVEXMPL1"
pub const MVEX_OFF_CTRL: usize = 0x0000_0000;
pub const MVEX_OFF_STAGE: usize = 0x0001_0000;
pub const MVEX_STAGE_CAP: usize = 31 << 20;

pub const MVEX_OFF_VIDEO_RING: usize = 0x0200_0000;
pub const MVEX_VIDEO_SLOTS: usize = 4;
pub const MVEX_VIDEO_SLOT_SIZE: usize = 36 << 20;
pub const MVEX_VIDEO_HDR_SIZE: usize = 64;

pub const MVEX_OFF_AUDIO_RING: usize = 0x0B00_0000;
pub const MVEX_AUDIO_RING_BYTES: usize = 32 << 20;
pub const MVEX_AUDIO_RING_MASK: usize = MVEX_AUDIO_RING_BYTES - 1;
pub const MVEX_AUDIO_OUT_RATE: u32 = 48_000;
pub const MVEX_AUDIO_OUT_CH: u16 = 2;

pub const MVEX_CMD_LOAD_BEGIN: u32 = 1;
pub const MVEX_CMD_LOAD_CHUNK: u32 = 2;
pub const MVEX_CMD_LOAD_COMMIT: u32 = 3;
pub const MVEX_CMD_PLAY: u32 = 4;
pub const MVEX_CMD_PAUSE: u32 = 5;
pub const MVEX_CMD_STOP: u32 = 6;
pub const MVEX_CMD_SEEK_MS: u32 = 7;
pub const MVEX_CMD_STEP_FRAME: u32 = 8;
pub const MVEX_CMD_SET_PARAMS: u32 = 9;
pub const MVEX_CMD_SHUTDOWN: u32 = 10;

pub const MVEX_STATE_IDLE: u32 = 0;
pub const MVEX_STATE_LOADING: u32 = 1;
pub const MVEX_STATE_READY: u32 = 2;
pub const MVEX_STATE_PLAYING: u32 = 3;
pub const MVEX_STATE_PAUSED: u32 = 4;
pub const MVEX_STATE_EOF: u32 = 5;
pub const MVEX_STATE_ERROR: u32 = 6;
pub const MVEX_STATE_BUFFERING: u32 = 7;

pub const MVEX_EQ_BANDS: usize = 8;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct MvexParams {
    pub volume_milli: i32,
    pub mute: i32,
    pub soft_clip: i32,
    pub eq_milli_db: [i32; MVEX_EQ_BANDS],
    pub brightness_milli: i32,
    pub contrast_milli: i32,
    pub saturation_milli: i32,
    pub gamma_milli: i32,
    pub fx_mode: u32,
    pub target_w: u32,
    pub target_h: u32,
    pub loop_enable: u32,
    pub viz_w: u32,
    pub viz_h: u32,
    pub pad: [u32; 2],
}

impl Default for MvexParams {
    fn default() -> Self {
        Self {
            volume_milli: 1000,
            mute: 0,
            soft_clip: 1,
            eq_milli_db: [0; MVEX_EQ_BANDS],
            brightness_milli: 0,
            contrast_milli: 1000,
            saturation_milli: 1000,
            gamma_milli: 1000,
            fx_mode: 0,
            target_w: 0,
            target_h: 0,
            loop_enable: 1,
            viz_w: 960,
            viz_h: 540,
            pad: [0; 2],
        }
    }
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct MvexVideoSlotHdr {
    pub seq: u64,
    pub frame_idx: u64,
    pub pts_us: u64,
    pub width: u32,
    pub height: u32,
    pub stride: u32,
    pub crc32_mvex: u32,
    pub decode_us: u64,
    pub mvex_ops_frame: u64,
    pub reserved: u64,
}

#[repr(C)]
pub struct MvexShmHdr {
    pub magic: u64,
    pub version: u32,
    pub card_pid: u32,
    pub card_heartbeat: u64,
    pub card_ready: u32,
    pub active_threads: u32,
    pub isa_x87_count: u32,
    pub isa_illegal_count: u32,
    pub vram_budget_bytes: u64,
    pub vram_used_bytes: u64,
    pub reserved0: u64,

    pub cmd_seq: u64,
    pub cmd_kind: u32,
    pub cmd_flags: u32,
    pub cmd_arg0: u64,
    pub cmd_arg1: u64,
    pub cmd_ack_seq: u64,
    pub cmd_status: i32,
    pub play_state: u32,
    pub reserved1: [u64; 2],

    pub media_fmt: u32,
    pub has_video: u32,
    pub has_audio: u32,
    pub src_w: u32,
    pub src_h: u32,
    pub out_w: u32,
    pub out_h: u32,
    pub fps_num: u32,
    pub fps_den: u32,
    pub audio_src_rate: u32,
    pub audio_src_ch: u32,
    pub audio_src_bits: u32,
    pub total_frames: u64,
    pub cur_frame: u64,
    pub total_duration_ms: u64,
    pub cur_pos_ms: u64,
    pub total_audio_samples: u64,
    pub cur_audio_sample: u64,

    pub video_latest_seq: u64,
    pub video_latest_slot: u32,
    pub avg_fps_x100: u32,
    pub audio_write_byte: u64,
    pub audio_read_byte: u64,
    pub last_video_us: u64,
    pub last_audio_us: u64,
    pub mvex_vec_ops_total: u64,
    pub mvex_idct_blocks_total: u64,
    pub mvex_pixels_total: u64,
    pub mvex_audio_samples_total: u64,
    pub card_file_bytes: u64,
    pub vram_cached_frames: u32,
    pub last_err_code: u32,

    pub params: MvexParams,

    pub vu_peak_l_milli: i32,
    pub vu_peak_r_milli: i32,
    pub vu_rms_l_milli: i32,
    pub vu_rms_r_milli: i32,
    pub spectrum_bins: [u16; 64],
    pub waveform_l: [i16; 128],
    pub waveform_r: [i16; 128],
    pub status_text: [u8; 128],
}

pub fn fmt_name(fmt: u32) -> &'static str {
    match fmt {
        1 => "AVI (MJPEG + PCM)",
        2 => "Y4M (YUV4MPEG2)",
        3 => "WAV (PCM)",
        4 => "FLAC (Lossless)",
        5 => "JPEG",
        6 => "BMP",
        7 => "PPM (P6)",
        8 => "WebM (VP9 + Opus CELT)",
        9 => "MKV (HEVC + Opus/DTS)",
        _ => "None",
    }
}

pub fn state_name(st: u32) -> &'static str {
    match st {
        MVEX_STATE_IDLE => "IDLE",
        MVEX_STATE_LOADING => "LOADING",
        MVEX_STATE_READY => "READY",
        MVEX_STATE_PLAYING => "PLAYING",
        MVEX_STATE_PAUSED => "PAUSED",
        MVEX_STATE_EOF => "EOF",
        MVEX_STATE_ERROR => "ERROR",
        MVEX_STATE_BUFFERING => "BUFFERING",
        _ => "UNKNOWN",
    }
}
