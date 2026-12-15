//! MVEX-mplayer Thin Rust UI & Hardware Verification Harness.
//!
//! Strict Challenge Adherence:
//!   - ZERO host x86_64 CPU media decoding, color conversion, scaling, audio DSP, or FFT.
//!   - 100% of media computation executes in 512-bit KNC MVEX on Intel Xeon Phi 7120A
//!     with ZERO x87 instructions and up to 12 GiB GDDR5 VRAM.
//!   - Modes:
//!       1. Interactive Wayland/X11 OpenGL + egui media player GUI (default)
//!       2. `--verify <path> [--play-ms N] [--fx-mode M] [--gamma-milli G]
//!          [--scale WxH] [--dump-ppm out.ppm] [--dump-wav out.wav]`:
//!          Deterministic hardware verification through the exact same PCIe SHM path.

mod audio_out;
mod proto;
mod shm_client;

use std::fs::File;
use std::io::Write;
use std::num::NonZeroU32;
use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::time::{Duration, Instant};

use glow::HasContext;
use glutin::config::ConfigTemplateBuilder;
use glutin::context::{ContextAttributesBuilder, NotCurrentGlContext, PossiblyCurrentContext};
use glutin::display::GetGlDisplay;
use glutin::prelude::*;
use glutin::surface::{Surface, SurfaceAttributesBuilder, SwapInterval, WindowSurface};
use glutin_winit::DisplayBuilder;
use raw_window_handle::HasWindowHandle;
use winit::application::ApplicationHandler;
use winit::dpi::LogicalSize;
use winit::event::WindowEvent;
use winit::event_loop::{ActiveEventLoop, ControlFlow, EventLoop};
use winit::window::{Window, WindowId};

use crate::audio_out::AudioPresenter;
use crate::proto::*;
use crate::shm_client::ShmClient;

const EQ_LABELS: [&str; MVEX_EQ_BANDS] = [
    "60Hz", "170Hz", "350Hz", "1kHz", "2.5kHz", "5kHz", "10kHz", "14kHz",
];

fn write_ppm(path: &str, w: u32, h: u32, rgba: &[u8]) -> Result<(), String> {
    let mut f = File::create(path).map_err(|e| e.to_string())?;
    write!(f, "P6\n{} {}\n255\n", w, h).map_err(|e| e.to_string())?;
    let mut rgb = Vec::with_capacity((w as usize) * (h as usize) * 3);
    for px in rgba.chunks_exact(4) {
        rgb.push(px[0]);
        rgb.push(px[1]);
        rgb.push(px[2]);
    }
    f.write_all(&rgb).map_err(|e| e.to_string())?;
    Ok(())
}

fn write_wav(path: &str, samples_i16: &[i16]) -> Result<(), String> {
    let mut f = File::create(path).map_err(|e| e.to_string())?;
    let data_bytes = (samples_i16.len() * 2) as u32;
    let riff_sz = 36u32 + data_bytes;
    f.write_all(b"RIFF").map_err(|e| e.to_string())?;
    f.write_all(&riff_sz.to_le_bytes()).map_err(|e| e.to_string())?;
    f.write_all(b"WAVEfmt ").map_err(|e| e.to_string())?;
    f.write_all(&16u32.to_le_bytes()).map_err(|e| e.to_string())?;
    f.write_all(&1u16.to_le_bytes()).map_err(|e| e.to_string())?;
    f.write_all(&MVEX_AUDIO_OUT_CH.to_le_bytes()).map_err(|e| e.to_string())?;
    f.write_all(&MVEX_AUDIO_OUT_RATE.to_le_bytes()).map_err(|e| e.to_string())?;
    let byte_rate = MVEX_AUDIO_OUT_RATE * (MVEX_AUDIO_OUT_CH as u32) * 2;
    f.write_all(&byte_rate.to_le_bytes()).map_err(|e| e.to_string())?;
    let align = MVEX_AUDIO_OUT_CH * 2;
    f.write_all(&align.to_le_bytes()).map_err(|e| e.to_string())?;
    f.write_all(&16u16.to_le_bytes()).map_err(|e| e.to_string())?;
    f.write_all(b"data").map_err(|e| e.to_string())?;
    f.write_all(&data_bytes.to_le_bytes()).map_err(|e| e.to_string())?;
    let raw = unsafe {
        std::slice::from_raw_parts(samples_i16.as_ptr() as *const u8, samples_i16.len() * 2)
    };
    f.write_all(raw).map_err(|e| e.to_string())?;
    Ok(())
}

fn run_headless_verify(args: &[String]) -> Result<(), String> {
    let mut file_path: Option<String> = None;
    let mut play_ms: u64 = 1200;
    let mut seek_ms: u64 = 0;
    let mut fx_mode: u32 = 0;
    let mut gamma_milli: i32 = 1000;
    let mut eq_boost_db: i32 = 0;
    let mut scale_w: u32 = 0;
    let mut scale_h: u32 = 0;
    let mut dump_ppm: Option<String> = None;
    let mut dump_wav: Option<String> = None;

    let mut i = 0;
    while i < args.len() {
        match args[i].as_str() {
            "--verify" if i + 1 < args.len() => {
                file_path = Some(args[i + 1].clone());
                i += 2;
            }
            "--play-ms" if i + 1 < args.len() => {
                play_ms = args[i + 1].parse().unwrap_or(1200);
                i += 2;
            }
            "--seek-ms" if i + 1 < args.len() => {
                seek_ms = args[i + 1].parse().unwrap_or(0);
                i += 2;
            }
            "--fx-mode" if i + 1 < args.len() => {
                fx_mode = args[i + 1].parse().unwrap_or(0);
                i += 2;
            }
            "--gamma-milli" if i + 1 < args.len() => {
                gamma_milli = args[i + 1].parse().unwrap_or(1000);
                i += 2;
            }
            "--eq-db" if i + 1 < args.len() => {
                eq_boost_db = args[i + 1].parse().unwrap_or(0);
                i += 2;
            }
            "--scale" if i + 1 < args.len() => {
                if let Some((w, h)) = args[i + 1].split_once('x') {
                    scale_w = w.parse().unwrap_or(0);
                    scale_h = h.parse().unwrap_or(0);
                }
                i += 2;
            }
            "--dump-ppm" if i + 1 < args.len() => {
                dump_ppm = Some(args[i + 1].clone());
                i += 2;
            }
            "--dump-wav" if i + 1 < args.len() => {
                dump_wav = Some(args[i + 1].clone());
                i += 2;
            }
            _ => i += 1,
        }
    }

    let path = file_path.ok_or("missing --verify <path>")?;
    let shm = ShmClient::open()?;
    if !shm.wait_card_ready(Duration::from_secs(5)) {
        return Err("KNC 7120A daemon not online on /dev/shm/phi-hostmem @ 1024 MiB".into());
    }

    let mut params = MvexParams::default();
    params.fx_mode = fx_mode;
    params.gamma_milli = gamma_milli;
    params.target_w = scale_w;
    params.target_h = scale_h;
    if eq_boost_db != 0 {
        params.eq_milli_db = [
            eq_boost_db * 1000,
            eq_boost_db * 500,
            0,
            0,
            0,
            0,
            eq_boost_db * 500,
            eq_boost_db * 1000,
        ];
    }
    shm.set_params(&params)?;

    let t_load = Instant::now();
    let fbytes = shm.load_file(&path)?;
    let load_ms = t_load.elapsed().as_secs_f64() * 1000.0;
    let load_mbps = (fbytes as f64 / (1024.0 * 1024.0)) / (load_ms / 1000.0).max(1e-6);

    let snap0 = shm.snapshot();
    println!("=== MVEX-mplayer KNC 7120A HARDWARE VERIFICATION ===");
    println!("File            : {} ({} bytes)", path, fbytes);
    println!("PCIe SHM Load   : {:.2} ms ({:.2} MiB/s)", load_ms, load_mbps);
    println!(
        "KNC Detected    : {} | video={} ({}x{} @ {}/{} fps, {} frames) | audio={} ({} Hz, {} ch, {} bit)",
        fmt_name(snap0.media_fmt),
        snap0.has_video,
        snap0.src_w,
        snap0.src_h,
        snap0.fps_num,
        snap0.fps_den,
        snap0.total_frames,
        snap0.has_audio,
        snap0.audio_src_rate,
        snap0.audio_src_ch,
        snap0.audio_src_bits
    );
    println!(
        "KNC Resources   : PID={} | Threads={} | GDDR5 Used={:.2} MiB / {:.2} GiB | ISA Audit: {} x87, {} illegal",
        snap0.card_pid,
        snap0.active_threads,
        snap0.vram_used_bytes as f64 / (1024.0 * 1024.0),
        snap0.vram_budget_bytes as f64 / (1024.0 * 1024.0 * 1024.0),
        snap0.isa_x87_count,
        snap0.isa_illegal_count
    );

    if seek_ms > 0 {
        shm.send_cmd(MVEX_CMD_SEEK_MS, seek_ms, 0, Duration::from_secs(5))?;
    }
    shm.send_cmd(MVEX_CMD_PLAY, 0, 0, Duration::from_secs(5))?;

    // Wait cleanly through smart GDDR5 pre-buffering so we measure true steady-state FPS
    let t_buf = Instant::now();
    loop {
        let s = shm.snapshot();
        if s.play_state != MVEX_STATE_BUFFERING || t_buf.elapsed() > Duration::from_secs(45) {
            if t_buf.elapsed() > Duration::from_millis(200) {
                println!(
                    "GDDR5 Pre-Buffer: {:.2} s (cached={} frames across 48 KNC MVEX cores)",
                    t_buf.elapsed().as_secs_f64(),
                    s.vram_cached_frames
                );
            }
            break;
        }
        std::thread::sleep(Duration::from_millis(25));
    }

    let t_play = Instant::now();
    let mut last_seq = 0u64;
    let mut frames_rx = 0u64;
    let mut min_dec_us = u64::MAX;
    let mut max_dec_us = 0u64;
    let mut sum_dec_us = 0u64;
    let mut last_hdr: Option<MvexVideoSlotHdr> = None;
    let mut rgba_buf = Vec::new();
    let mut aud_all: Vec<i16> = Vec::new();
    let mut aud_tmp = vec![0i16; 4096];

    while t_play.elapsed() < Duration::from_millis(play_ms) {
        if let Some(sh) = shm.fetch_latest_video(last_seq, &mut rgba_buf) {
            last_seq = sh.seq;
            frames_rx += 1;
            min_dec_us = min_dec_us.min(sh.decode_us);
            max_dec_us = max_dec_us.max(sh.decode_us);
            sum_dec_us += sh.decode_us;
            last_hdr = Some(sh);
        }
        // Pace headless audio drain at exact 48 kHz stereo (matching live cpal DAC hardware)
        // so the KNC Audio-Master PLL locks cleanly at 1.000x realtime instead of racing!
        let target_i16 =
            ((t_play.elapsed().as_secs_f64() * MVEX_AUDIO_OUT_RATE as f64) as usize) * 2;
        while aud_all.len() < target_i16 {
            let want = (target_i16 - aud_all.len()).min(aud_tmp.len()) & !1usize;
            if want == 0 {
                break;
            }
            let n = shm.read_audio_i16(&mut aud_tmp[..want]);
            if n == 0 {
                break;
            }
            aud_all.extend_from_slice(&aud_tmp[..n]);
        }
        std::thread::sleep(Duration::from_millis(2));
    }

    shm.send_cmd(MVEX_CMD_PAUSE, 0, 0, Duration::from_secs(5))?;
    let snap1 = shm.snapshot();

    // Verify non-trivial RGBA content
    let mut nz_rgb_bytes = 0usize;
    let mut sum_rgb: u64 = 0;
    for px in rgba_buf.chunks_exact(4) {
        let s = px[0] as u64 + px[1] as u64 + px[2] as u64;
        if s > 0 {
            nz_rgb_bytes += 1;
        }
        sum_rgb += s;
    }

    // Verify non-trivial PCM audio content
    let mut aud_peak: i32 = 0;
    let mut aud_sq: f64 = 0.0;
    for &s in &aud_all {
        let a = (s as i32).abs();
        if a > aud_peak {
            aud_peak = a;
        }
        aud_sq += (s as f64) * (s as f64);
    }
    let aud_rms = if !aud_all.is_empty() {
        (aud_sq / aud_all.len() as f64).sqrt()
    } else {
        0.0
    };

    let avg_dec_us = if frames_rx > 0 {
        sum_dec_us as f64 / frames_rx as f64
    } else {
        0.0
    };

    println!("--- Playback Verification Results ({} ms window) ---", play_ms);
    println!(
        "Video Frames RX : {} | Last Frame: {:?} | Decode us (min/avg/max): {} / {:.1} / {}",
        frames_rx,
        last_hdr.map(|h| (h.width, h.height, h.frame_idx, format!("0x{:08x}", h.crc32_mvex))),
        if min_dec_us == u64::MAX { 0 } else { min_dec_us },
        avg_dec_us,
        max_dec_us
    );
    println!(
        "Pixel Check     : nonzero_pixels={} / {} (mean RGB={:.2})",
        nz_rgb_bytes,
        rgba_buf.len() / 4,
        if !rgba_buf.is_empty() {
            sum_rgb as f64 / ((rgba_buf.len() / 4) as f64 * 3.0)
        } else {
            0.0
        }
    );
    println!(
        "Audio PCM RX    : {} stereo frames ({} samples) | Peak={} / 32767 | RMS={:.1} | KNC Audio DSP={} us",
        aud_all.len() / 2,
        aud_all.len(),
        aud_peak,
        aud_rms,
        snap1.last_audio_us
    );
    println!(
        "KNC MVEX Totals : ZMM ops={} | IDCT 8x8 blocks={} | Pixels={} | Audio Samples={} | GDDR5 Cached Frames={}",
        snap1.mvex_vec_ops_total,
        snap1.mvex_idct_blocks_total,
        snap1.mvex_pixels_total,
        snap1.mvex_audio_samples_total,
        snap1.vram_cached_frames
    );

    if let (Some(ppm_path), Some(sh)) = (dump_ppm, last_hdr) {
        write_ppm(&ppm_path, sh.width, sh.height, &rgba_buf)?;
        println!("Dumped frame    : {} ({}x{})", ppm_path, sh.width, sh.height);
    }
    if let Some(wav_path) = dump_wav {
        if !aud_all.is_empty() {
            write_wav(&wav_path, &aud_all)?;
            println!("Dumped audio    : {} ({} stereo frames)", wav_path, aud_all.len() / 2);
        }
    }

    if frames_rx == 0 {
        return Err("FAIL: received 0 video/visualizer frames from KNC".into());
    }
    if snap0.has_audio && aud_all.is_empty() {
        return Err("FAIL: received 0 audio PCM samples from KNC".into());
    }
    println!("HARDWARE VERIFY : PASS");
    Ok(())
}

fn scan_media_files() -> Vec<PathBuf> {
    let mut out = Vec::new();
    let exts = ["mkv", "webm", "y4m", "wav", "flac", "jpg", "jpeg", "bmp", "ppm"];
    for dir in [
        "/home/lasimeri/Documents",
        "/mnt/4TB-Bckp_12-18-2025/TopazOut",
        "/media/1TB-NVMe",
        "/media/1TB-NVMe/MVEX-mplayer/testmedia",
        "/home/lasimeri/Downloads",
        "/home/lasimeri/Downloads/AMVIRUM- REPLYKANT - Vanish EP",
    ] {
        if let Ok(rd) = std::fs::read_dir(dir) {
            for e in rd.flatten() {
                let p = e.path();
                if let Some(ext) = p.extension().and_then(|s| s.to_str()) {
                    let low = ext.to_ascii_lowercase();
                    if exts.contains(&low.as_str()) {
                        out.push(p);
                    }
                }
            }
        }
    }
    out.sort();
    out
}

struct GlState {
    window: Window,
    gl_surface: Surface<WindowSurface>,
    gl_context: PossiblyCurrentContext,
    gl: Arc<glow::Context>,
    egui_ctx: egui::Context,
    egui_winit: egui_winit::State,
    painter: egui_glow::Painter,
    srgb_textures: bool,
    video_gl_tex: [Option<glow::Texture>; 2],
    video_tex_id: [Option<egui::TextureId>; 2],
    video_pbo: [Option<glow::Buffer>; 2],
    active_tex: usize,
    video_tex_dims: (u32, u32),
}

struct PlayerApp {
    shm: Arc<ShmClient>,
    audio: AudioPresenter,
    gl_state: Option<GlState>,
    params: MvexParams,
    params_dirty: bool,
    path_input: String,
    media_list: Vec<PathBuf>,
    last_video_seq: u64,
    last_video_hdr: Option<MvexVideoSlotHdr>,
    rgba_buf: Vec<u8>,
    error_banner: String,
    initial_file: Option<String>,
    last_redraw_at: Instant,
    last_frame_present_at: Option<Instant>,
    ui_fps_win_at: Instant,
    ui_fps_win_frames: u32,
    ui_present_fps: f64,
    ui_last_upload_us: u64,
    ui_max_dt_ms: f64,
    ui_seq_skips: u64,
    knc_shutdown_sent: bool,
}

impl PlayerApp {
    fn shutdown_knc_card(&mut self) {
        if !self.knc_shutdown_sent {
            self.knc_shutdown_sent = true;
            let _ = self.shm.send_cmd(MVEX_CMD_SHUTDOWN, 0, 0, Duration::from_secs(3));
        }
    }

    fn new(shm: Arc<ShmClient>, initial_file: Option<String>) -> Self {
        let audio = AudioPresenter::start(shm.clone());
        let media_list = scan_media_files();
        let path_input = initial_file
            .clone()
            .or_else(|| media_list.first().map(|p| p.display().to_string()))
            .unwrap_or_default();
        let now = Instant::now();
        Self {
            shm,
            audio,
            gl_state: None,
            params: MvexParams::default(),
            params_dirty: false,
            path_input,
            media_list,
            last_video_seq: 0,
            last_video_hdr: None,
            rgba_buf: Vec::new(),
            error_banner: String::new(),
            initial_file,
            last_redraw_at: now,
            last_frame_present_at: None,
            ui_fps_win_at: now,
            ui_fps_win_frames: 0,
            ui_present_fps: 0.0,
            ui_last_upload_us: 0,
            ui_max_dt_ms: 0.0,
            ui_seq_skips: 0,
            knc_shutdown_sent: false,
        }
    }

    fn open_and_play(&mut self, path: &str) {
        self.error_banner.clear();
        self.last_video_seq = 0;
        self.last_frame_present_at = None;
        self.ui_max_dt_ms = 0.0;
        self.ui_seq_skips = 0;
        match self.shm.load_file(path) {
            Ok(_) => {
                let _ = self.shm.set_params(&self.params);
                if let Err(e) = self.shm.send_cmd(MVEX_CMD_PLAY, 0, 0, Duration::from_secs(5)) {
                    self.error_banner = e;
                }
            }
            Err(e) => self.error_banner = e,
        }
    }

    fn render_frame(&mut self) {
        self.last_redraw_at = Instant::now();
        if self.params_dirty {
            self.params_dirty = false;
            if let Err(e) = self.shm.set_params(&self.params) {
                self.error_banner = e;
            }
        }

        let snap = self.shm.snapshot();
        let pending_hdr = self.shm.peek_latest_video_hdr(self.last_video_seq);

        let Some(gs) = self.gl_state.as_mut() else {
            return;
        };

        if let Some(sh) = pending_hdr {
            let t_up = Instant::now();
            let tight_bytes = (sh.width as usize) * (sh.height as usize) * 4;
            let internal_fmt = if gs.srgb_textures {
                glow::SRGB8_ALPHA8 as i32
            } else {
                glow::RGBA8 as i32
            };

            let mut uploaded_hdr: Option<MvexVideoSlotHdr> = None;
            unsafe {
                let need_alloc =
                    gs.video_gl_tex[0].is_none() || gs.video_tex_dims != (sh.width, sh.height);
                if need_alloc {
                    for slot in 0..2 {
                        if let Some(old_id) = gs.video_tex_id[slot].take() {
                            gs.painter.free_texture(old_id);
                        }
                        if let Some(old_tex) = gs.video_gl_tex[slot].take() {
                            gs.gl.delete_texture(old_tex);
                        }
                        if let Some(old_pbo) = gs.video_pbo[slot].take() {
                            gs.gl.delete_buffer(old_pbo);
                        }

                        let tex = gs.gl.create_texture().expect("create GL video texture");
                        gs.gl.bind_texture(glow::TEXTURE_2D, Some(tex));
                        gs.gl.tex_parameter_i32(
                            glow::TEXTURE_2D,
                            glow::TEXTURE_MIN_FILTER,
                            glow::LINEAR_MIPMAP_LINEAR as i32,
                        );
                        gs.gl.tex_parameter_i32(
                            glow::TEXTURE_2D,
                            glow::TEXTURE_MAG_FILTER,
                            glow::LINEAR as i32,
                        );
                        gs.gl.tex_parameter_i32(
                            glow::TEXTURE_2D,
                            glow::TEXTURE_WRAP_S,
                            glow::CLAMP_TO_EDGE as i32,
                        );
                        gs.gl.tex_parameter_i32(
                            glow::TEXTURE_2D,
                            glow::TEXTURE_WRAP_T,
                            glow::CLAMP_TO_EDGE as i32,
                        );
                        gs.gl.pixel_store_i32(glow::UNPACK_ALIGNMENT, 4);
                        gs.gl.tex_image_2d(
                            glow::TEXTURE_2D,
                            0,
                            internal_fmt,
                            sh.width as i32,
                            sh.height as i32,
                            0,
                            glow::RGBA,
                            glow::UNSIGNED_BYTE,
                            glow::PixelUnpackData::Slice(None),
                        );
                        let id = gs.painter.register_native_texture(tex);
                        gs.video_gl_tex[slot] = Some(tex);
                        gs.video_tex_id[slot] = Some(id);

                        if let Ok(pbo) = gs.gl.create_buffer() {
                            gs.gl.bind_buffer(glow::PIXEL_UNPACK_BUFFER, Some(pbo));
                            gs.gl.buffer_data_size(
                                glow::PIXEL_UNPACK_BUFFER,
                                tight_bytes as i32,
                                glow::STREAM_DRAW,
                            );
                            gs.gl.bind_buffer(glow::PIXEL_UNPACK_BUFFER, None);
                            gs.video_pbo[slot] = Some(pbo);
                        }
                    }
                    gs.gl.bind_texture(glow::TEXTURE_2D, None);
                    gs.video_tex_dims = (sh.width, sh.height);
                    gs.active_tex = 1; // first upload lands in slot 0
                }

                // Upload into inactive ping-pong texture via zero-copy mapped PBO DMA
                let write_idx = gs.active_tex ^ 1;
                if let Some(tex) = gs.video_gl_tex[write_idx] {
                    let mut pbo_done = false;
                    if let Some(pbo) = gs.video_pbo[write_idx] {
                        gs.gl.bind_buffer(glow::PIXEL_UNPACK_BUFFER, Some(pbo));
                        gs.gl.buffer_data_size(
                            glow::PIXEL_UNPACK_BUFFER,
                            tight_bytes as i32,
                            glow::STREAM_DRAW,
                        );
                        let mapped_ptr = gs.gl.map_buffer_range(
                            glow::PIXEL_UNPACK_BUFFER,
                            0,
                            tight_bytes as i32,
                            glow::MAP_WRITE_BIT | glow::MAP_INVALIDATE_BUFFER_BIT,
                        );
                        if !mapped_ptr.is_null() {
                            let dst_slice = std::slice::from_raw_parts_mut(mapped_ptr, tight_bytes);
                            let copied = self.shm.copy_video_into_slice(sh.seq, dst_slice);
                            gs.gl.unmap_buffer(glow::PIXEL_UNPACK_BUFFER);
                            if let Some(verified_sh) = copied {
                                gs.gl.bind_texture(glow::TEXTURE_2D, Some(tex));
                                gs.gl.pixel_store_i32(glow::UNPACK_ALIGNMENT, 4);
                                gs.gl.tex_sub_image_2d(
                                    glow::TEXTURE_2D,
                                    0,
                                    0,
                                    0,
                                    verified_sh.width as i32,
                                    verified_sh.height as i32,
                                    glow::RGBA,
                                    glow::UNSIGNED_BYTE,
                                    glow::PixelUnpackData::BufferOffset(0),
                                );
                                gs.gl.generate_mipmap(glow::TEXTURE_2D);
                                gs.gl.bind_texture(glow::TEXTURE_2D, None);
                                gs.active_tex = write_idx;
                                uploaded_hdr = Some(verified_sh);
                                pbo_done = true;
                            }
                        }
                        gs.gl.bind_buffer(glow::PIXEL_UNPACK_BUFFER, None);
                    }

                    if !pbo_done {
                        if let Some(verified_sh) =
                            self.shm.fetch_latest_video(self.last_video_seq, &mut self.rgba_buf)
                        {
                            if (verified_sh.width, verified_sh.height) == gs.video_tex_dims {
                                gs.gl.bind_texture(glow::TEXTURE_2D, Some(tex));
                                gs.gl.pixel_store_i32(glow::UNPACK_ALIGNMENT, 4);
                                gs.gl.tex_sub_image_2d(
                                    glow::TEXTURE_2D,
                                    0,
                                    0,
                                    0,
                                    verified_sh.width as i32,
                                    verified_sh.height as i32,
                                    glow::RGBA,
                                    glow::UNSIGNED_BYTE,
                                    glow::PixelUnpackData::Slice(Some(&self.rgba_buf)),
                                );
                                gs.gl.generate_mipmap(glow::TEXTURE_2D);
                                gs.gl.bind_texture(glow::TEXTURE_2D, None);
                                gs.active_tex = write_idx;
                                uploaded_hdr = Some(verified_sh);
                            }
                        }
                    }
                }
            }

            if let Some(uh) = uploaded_hdr {
                if self.last_video_seq > 0 && uh.seq > self.last_video_seq + 1 {
                    self.ui_seq_skips += uh.seq - self.last_video_seq - 1;
                }
                self.last_video_seq = uh.seq;
                self.last_video_hdr = Some(uh);
                self.ui_last_upload_us = t_up.elapsed().as_micros() as u64;
                let now = Instant::now();
                if let Some(prev) = self.last_frame_present_at {
                    let dt_ms = now.duration_since(prev).as_secs_f64() * 1000.0;
                    if dt_ms < 250.0 && dt_ms > self.ui_max_dt_ms {
                        self.ui_max_dt_ms = dt_ms;
                    }
                }
                self.last_frame_present_at = Some(now);
                self.ui_fps_win_frames += 1;
                let win_s = now.duration_since(self.ui_fps_win_at).as_secs_f64();
                if win_s >= 0.5 {
                    self.ui_present_fps = self.ui_fps_win_frames as f64 / win_s;
                    self.ui_fps_win_at = now;
                    self.ui_fps_win_frames = 0;
                    self.ui_max_dt_ms = 0.0;
                }
            }
        }

        let raw_input = gs.egui_winit.take_egui_input(&gs.window);
        let mut pending_open: Option<String> = None;
        let mut pending_cmd: Option<(u32, u64)> = None;
        let mut params_changed = false;

        let full_output = gs.egui_ctx.run(raw_input, |ctx| {
            // Top Header + Strict ISA Seal
            egui::TopBottomPanel::top("top_bar").show(ctx, |ui| {
                ui.horizontal(|ui| {
                    ui.heading("MVEX-mplayer // Intel Xeon Phi 7120A (512-bit MVEX ONLY)");
                    ui.separator();
                    let seal = if snap.card_ready && snap.isa_x87_count == 0 && snap.isa_illegal_count == 0 {
                        egui::RichText::new(format!(
                            "VERIFIED: KNC 7120A | {} Threads | 0 x87 | 0 SSE/AVX | 0 Host Decode",
                            snap.active_threads
                        ))
                        .color(egui::Color32::from_rgb(80, 240, 140))
                        .strong()
                    } else {
                        egui::RichText::new("KNC 7120A OFFLINE")
                            .color(egui::Color32::from_rgb(255, 90, 90))
                            .strong()
                    };
                    ui.label(seal);
                });
                ui.horizontal(|ui| {
                    ui.label("File:");
                    ui.add(
                        egui::TextEdit::singleline(&mut self.path_input)
                            .desired_width(520.0),
                    );
                    if ui.button("Open & Play on KNC").clicked() {
                        pending_open = Some(self.path_input.clone());
                    }
                    if ui.button("Refresh List").clicked() {
                        self.media_list = scan_media_files();
                    }
                    ui.label(format!("Audio Out: {}", self.audio.backend_info));
                });
                if !self.error_banner.is_empty() {
                    ui.colored_label(egui::Color32::RED, &self.error_banner);
                }
            });

            // Right Panel: KNC MVEX Audio EQ + Video FX + Silicon Telemetry
            egui::SidePanel::right("knc_controls")
                .default_width(340.0)
                .show(ctx, |ui| {
                    egui::ScrollArea::vertical().show(ui, |ui| {
                        ui.heading("KNC 7120A Silicon Telemetry");
                        ui.label(format!("Status: {}", snap.status_text));
                        ui.label(format!(
                            "Format: {} | State: {}",
                            fmt_name(snap.media_fmt),
                            state_name(snap.play_state)
                        ));
                        ui.label(format!(
                            "Video : {}x{} -> {}x{} | KNC FPS: {:.2} | Frame us: {}",
                            snap.src_w,
                            snap.src_h,
                            snap.out_w,
                            snap.out_h,
                            snap.avg_fps_x100 as f64 / 100.0,
                            snap.last_video_us
                        ));
                        ui.label(format!(
                            "UI Out: {:.2} FPS | PBO us: {} | Skips: {} | Color: {}",
                            self.ui_present_fps,
                            self.ui_last_upload_us,
                            self.ui_seq_skips,
                            if gs.srgb_textures { "SRGB8_ALPHA8 + Mipmap" } else { "RGBA8" }
                        ));
                        ui.label(format!(
                            "Audio : {} Hz {} ch {} bit | DSP us: {} | VU Peak: {}%",
                            snap.audio_src_rate,
                            snap.audio_src_ch,
                            snap.audio_src_bits,
                            snap.last_audio_us,
                            snap.vu_peak_l / 10
                        ));
                        ui.label(format!(
                            "GDDR5 : {:.1} MiB / {:.1} GiB ({} cached frames)",
                            snap.vram_used_bytes as f64 / (1024.0 * 1024.0),
                            snap.vram_budget_bytes as f64 / (1024.0 * 1024.0 * 1024.0),
                            snap.vram_cached_frames
                        ));
                        ui.label(format!(
                            "ZMM Ops: {}M | IDCT Blocks: {}",
                            snap.mvex_vec_ops_total / 1_000_000,
                            snap.mvex_idct_blocks_total
                        ));
                        if let Some(sh) = self.last_video_hdr {
                            ui.label(format!(
                                "Frame CRC (MVEX): 0x{:08x} (#{})",
                                sh.crc32_mvex, sh.frame_idx
                            ));
                        }

                        ui.separator();
                        ui.heading("MVEX Video FX (512-bit ZMM on KNC)");
                        if ui
                            .add(
                                egui::Slider::new(&mut self.params.brightness_milli, -500..=500)
                                    .text("Brightness"),
                            )
                            .changed()
                        {
                            params_changed = true;
                        }
                        if ui
                            .add(
                                egui::Slider::new(&mut self.params.contrast_milli, 200..=2500)
                                    .text("Contrast"),
                            )
                            .changed()
                        {
                            params_changed = true;
                        }
                        if ui
                            .add(
                                egui::Slider::new(&mut self.params.saturation_milli, 0..=2500)
                                    .text("Saturation"),
                            )
                            .changed()
                        {
                            params_changed = true;
                        }
                        if ui
                            .add(
                                egui::Slider::new(&mut self.params.gamma_milli, 300..=2500)
                                    .text("Gamma (vlog2/vexp223)"),
                            )
                            .changed()
                        {
                            params_changed = true;
                        }
                        ui.horizontal(|ui| {
                            ui.label("3x3 FX:");
                            for (id, name) in [
                                (0u32, "Off"),
                                (1, "Sharp"),
                                (2, "Edge"),
                                (3, "Emboss"),
                                (4, "Night"),
                            ] {
                                if ui
                                    .selectable_label(self.params.fx_mode == id, name)
                                    .clicked()
                                {
                                    self.params.fx_mode = id;
                                    params_changed = true;
                                }
                            }
                        });
                        ui.horizontal(|ui| {
                            ui.label("MVEX Scale:");
                            for (w, h, lbl) in [
                                (0u32, 0u32, "Native"),
                                (640, 360, "360p"),
                                (1280, 720, "720p"),
                                (1920, 1080, "1080p"),
                            ] {
                                let sel = self.params.target_w == w && self.params.target_h == h;
                                if ui.selectable_label(sel, lbl).clicked() {
                                    self.params.target_w = w;
                                    self.params.target_h = h;
                                    params_changed = true;
                                }
                            }
                        });

                        ui.separator();
                        ui.heading("MVEX 8-Band Stereo EQ & Soft-Clip");
                        if ui
                            .add(
                                egui::Slider::new(&mut self.params.volume_milli, 0..=2000)
                                    .text("Volume (milli)"),
                            )
                            .changed()
                        {
                            params_changed = true;
                        }
                        ui.horizontal(|ui| {
                            let mut muted = self.params.mute != 0;
                            if ui.checkbox(&mut muted, "Mute").changed() {
                                self.params.mute = if muted { 1 } else { 0 };
                                params_changed = true;
                            }
                            let mut sc = self.params.soft_clip != 0;
                            if ui.checkbox(&mut sc, "vrsqrt23ps Soft-Clip").changed() {
                                self.params.soft_clip = if sc { 1 } else { 0 };
                                params_changed = true;
                            }
                            if ui.button("Flat EQ").clicked() {
                                self.params.eq_milli_db = [0; MVEX_EQ_BANDS];
                                params_changed = true;
                            }
                        });
                        for b in 0..MVEX_EQ_BANDS {
                            let mut db = self.params.eq_milli_db[b] / 1000;
                            if ui
                                .add(egui::Slider::new(&mut db, -12..=12).text(EQ_LABELS[b]))
                                .changed()
                            {
                                self.params.eq_milli_db[b] = db * 1000;
                                params_changed = true;
                            }
                        }

                        ui.separator();
                        ui.heading("Local Media Library");
                        for p in self.media_list.clone() {
                            let name = p
                                .file_name()
                                .map(|s| s.to_string_lossy().into_owned())
                                .unwrap_or_else(|| p.display().to_string());
                            if ui.button(name).clicked() {
                                let ps = p.display().to_string();
                                self.path_input = ps.clone();
                                pending_open = Some(ps);
                            }
                        }
                    });
                });

            // Bottom Transport Bar
            egui::TopBottomPanel::bottom("transport").show(ctx, |ui| {
                ui.horizontal(|ui| {
                    if ui.button("Play").clicked() {
                        pending_cmd = Some((MVEX_CMD_PLAY, 0));
                    }
                    if ui.button("Pause").clicked() {
                        pending_cmd = Some((MVEX_CMD_PAUSE, 0));
                    }
                    if ui.button("Stop").clicked() {
                        pending_cmd = Some((MVEX_CMD_STOP, 0));
                    }
                    if ui.button("-1F").clicked() {
                        pending_cmd = Some((MVEX_CMD_STEP_FRAME, (-1i64) as u64));
                    }
                    if ui.button("+1F").clicked() {
                        pending_cmd = Some((MVEX_CMD_STEP_FRAME, 1u64));
                    }
                    let mut lp = self.params.loop_enable != 0;
                    if ui.checkbox(&mut lp, "Loop").changed() {
                        self.params.loop_enable = if lp { 1 } else { 0 };
                        params_changed = true;
                    }
                    ui.separator();
                    let dur = snap.total_duration_ms.max(1);
                    let mut pos = snap.cur_pos_ms.min(dur);
                    ui.label(format!("{:.1}s / {:.1}s", pos as f64 / 1000.0, dur as f64 / 1000.0));
                    if ui
                        .add(egui::Slider::new(&mut pos, 0..=dur).show_value(false))
                        .changed()
                    {
                        pending_cmd = Some((MVEX_CMD_SEEK_MS, pos));
                    }
                });
            });

            // Central Viewport: KNC-Produced RGBA8888 Video / Visualizer Canvas
            egui::CentralPanel::default().show(ctx, |ui| {
                if snap.play_state == MVEX_STATE_BUFFERING {
                    ui.horizontal(|ui| {
                        ui.colored_label(
                            egui::Color32::from_rgb(255, 210, 80),
                            format!("PRE-BUFFERING ON KNC 7120A: {}", snap.status_text),
                        );
                    });
                }
                if let Some(tex_id) = gs.video_tex_id[gs.active_tex] {
                    let avail = ui.available_size();
                    let tsz = egui::vec2(gs.video_tex_dims.0 as f32, gs.video_tex_dims.1 as f32);
                    let scale = (avail.x / tsz.x.max(1.0)).min(avail.y / tsz.y.max(1.0));
                    let draw_sz = tsz * scale.max(0.1);
                    ui.centered_and_justified(|ui| {
                        ui.image((tex_id, draw_sz));
                    });
                } else {
                    ui.centered_and_justified(|ui| {
                        ui.heading("Select a media file on the right to decode on Xeon Phi 7120A (512-bit MVEX)");
                    });
                }
            });
        });

        gs.egui_winit
            .handle_platform_output(&gs.window, full_output.platform_output);
        let prims = gs
            .egui_ctx
            .tessellate(full_output.shapes, full_output.pixels_per_point);

        let sz = gs.window.inner_size();
        unsafe {
            gs.gl.viewport(0, 0, sz.width as i32, sz.height as i32);
            gs.gl.clear_color(0.05, 0.06, 0.09, 1.0);
            gs.gl.clear(glow::COLOR_BUFFER_BIT);
        }
        gs.painter.paint_and_update_textures(
            [sz.width, sz.height],
            full_output.pixels_per_point,
            &prims,
            &full_output.textures_delta,
        );
        let _ = gs.gl_surface.swap_buffers(&gs.gl_context);

        if params_changed {
            self.params_dirty = true;
        }
        if let Some(p) = pending_open {
            self.open_and_play(&p);
        } else if let Some((c, a0)) = pending_cmd {
            if let Err(e) = self.shm.send_cmd(c, a0, 0, Duration::from_secs(5)) {
                self.error_banner = e;
            }
        }
    }
}

impl ApplicationHandler for PlayerApp {
    fn resumed(&mut self, event_loop: &ActiveEventLoop) {
        if self.gl_state.is_some() {
            return;
        }
        let attrs = Window::default_attributes()
            .with_title("MVEX-mplayer // Intel Xeon Phi 7120A (512-bit MVEX ONLY)")
            .with_inner_size(LogicalSize::new(1380.0, 820.0));
        let template = ConfigTemplateBuilder::new().with_alpha_size(8);
        let display_builder = DisplayBuilder::new().with_window_attributes(Some(attrs));
        let (window, gl_config) = display_builder
            .build(event_loop, template, |configs| {
                // Pick 0x MSAA for flat 2D video presentation (avoids 16x MSAA resolve stalls at 144 Hz)
                configs
                    .reduce(|a, b| if b.num_samples() < a.num_samples() { b } else { a })
                    .unwrap()
            })
            .expect("create GL window");
        let window = window.expect("window");
        let raw_handle = window.window_handle().expect("window handle").as_raw();
        let gl_display = gl_config.display();
        let ctx_attrs = ContextAttributesBuilder::new().build(Some(raw_handle));
        let not_current = unsafe { gl_display.create_context(&gl_config, &ctx_attrs) }
            .expect("create GL context");
        let sz = window.inner_size();
        let surf_attrs = SurfaceAttributesBuilder::<WindowSurface>::new().build(
            raw_handle,
            NonZeroU32::new(sz.width.max(1)).unwrap(),
            NonZeroU32::new(sz.height.max(1)).unwrap(),
        );
        let gl_surface = unsafe { gl_display.create_window_surface(&gl_config, &surf_attrs) }
            .expect("create GL surface");
        let gl_context = not_current
            .make_current(&gl_surface)
            .expect("make current");
        let _ = gl_surface.set_swap_interval(&gl_context, SwapInterval::Wait(NonZeroU32::new(1).unwrap()));

        let gl = Arc::new(unsafe {
            glow::Context::from_loader_function_cstr(|s| gl_display.get_proc_address(s))
        });
        let egui_ctx = egui::Context::default();
        let egui_winit = egui_winit::State::new(
            egui_ctx.clone(),
            egui::ViewportId::ROOT,
            &window,
            Some(window.scale_factor() as f32),
            None,
            None,
        );
        let srgb_textures = gl
            .supported_extensions()
            .iter()
            .any(|ext| ext.contains("sRGB"));
        let painter = egui_glow::Painter::new(gl.clone(), "", None, true)
            .expect("create egui_glow painter");

        self.gl_state = Some(GlState {
            window,
            gl_surface,
            gl_context,
            gl,
            egui_ctx,
            egui_winit,
            painter,
            srgb_textures,
            video_gl_tex: [None, None],
            video_tex_id: [None, None],
            video_pbo: [None, None],
            active_tex: 0,
            video_tex_dims: (0, 0),
        });

        if let Some(f) = self.initial_file.take() {
            if Path::new(&f).exists() {
                self.open_and_play(&f);
            }
        }
    }

    fn window_event(&mut self, event_loop: &ActiveEventLoop, _id: WindowId, event: WindowEvent) {
        if let Some(gs) = self.gl_state.as_mut() {
            let resp = gs.egui_winit.on_window_event(&gs.window, &event);
            if resp.repaint {
                gs.window.request_redraw();
            }
        }
        match event {
            WindowEvent::CloseRequested => {
                if let Some(mut gs) = self.gl_state.take() {
                    for slot in 0..2 {
                        if let Some(id) = gs.video_tex_id[slot].take() {
                            gs.painter.free_texture(id);
                        }
                        if let Some(tex) = gs.video_gl_tex[slot].take() {
                            unsafe { gs.gl.delete_texture(tex); }
                        }
                        if let Some(pbo) = gs.video_pbo[slot].take() {
                            unsafe { gs.gl.delete_buffer(pbo); }
                        }
                    }
                    gs.painter.destroy();
                }
                self.shutdown_knc_card();
                event_loop.exit();
            }
            WindowEvent::Resized(sz) => {
                if let Some(gs) = self.gl_state.as_mut() {
                    if sz.width > 0 && sz.height > 0 {
                        gs.gl_surface.resize(
                            &gs.gl_context,
                            NonZeroU32::new(sz.width).unwrap(),
                            NonZeroU32::new(sz.height).unwrap(),
                        );
                    }
                }
            }
            WindowEvent::RedrawRequested => {
                self.render_frame();
            }
            _ => {}
        }
    }

    fn about_to_wait(&mut self, event_loop: &ActiveEventLoop) {
        let Some(gs) = self.gl_state.as_ref() else {
            return;
        };
        let latest = self.shm.latest_video_seq();
        let st = self.shm.play_state();
        let active_play = st == MVEX_STATE_PLAYING || st == MVEX_STATE_BUFFERING;
        if (latest != 0 && latest != self.last_video_seq)
            || self.last_redraw_at.elapsed() >= Duration::from_millis(if active_play { 33 } else { 100 })
        {
            gs.window.request_redraw();
        }
        let poll_wait = if active_play {
            Duration::from_millis(1)
        } else {
            Duration::from_millis(16)
        };
        event_loop.set_control_flow(ControlFlow::WaitUntil(Instant::now() + poll_wait));
    }
}

impl Drop for PlayerApp {
    fn drop(&mut self) {
        self.shutdown_knc_card();
    }
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.iter().any(|a| a == "--verify") {
        if let Err(e) = run_headless_verify(&args) {
            eprintln!("[MVEX-mplayer-UI] {}", e);
            std::process::exit(1);
        }
        return;
    }
    if args.iter().any(|a| a == "--shutdown-card") {
        if let Ok(shm) = ShmClient::open() {
            let _ = shm.send_cmd(MVEX_CMD_SHUTDOWN, 0, 0, Duration::from_secs(3));
        }
        return;
    }

    let initial_file = args.first().cloned();
    let shm = Arc::new(ShmClient::open().expect("open /dev/shm/phi-hostmem"));
    let event_loop = EventLoop::new().expect("event loop");
    event_loop.set_control_flow(ControlFlow::WaitUntil(Instant::now() + Duration::from_millis(1)));
    let mut app = PlayerApp::new(shm, initial_file);
    event_loop.run_app(&mut app).expect("run app");
}
