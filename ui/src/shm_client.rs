//! Zero-copy PCIe Shared-Memory client between Host Rust UI and KNC 7120A Daemon.
//! Maps `/dev/shm/phi-hostmem` at [1024, 1280) MiB.

use std::fs::OpenOptions;
use std::io::Read;
use std::os::unix::io::AsRawFd;
use std::path::Path;
use std::ptr;
use std::sync::atomic::{fence, Ordering};
use std::time::{Duration, Instant};

use crate::proto::*;

pub struct TelemetrySnapshot {
    pub card_ready: bool,
    pub card_pid: u32,
    pub heartbeat: u64,
    pub active_threads: u32,
    pub isa_x87_count: u32,
    pub isa_illegal_count: u32,
    pub vram_budget_bytes: u64,
    pub vram_used_bytes: u64,
    pub vram_cached_frames: u32,
    pub play_state: u32,
    pub media_fmt: u32,
    pub has_video: bool,
    pub has_audio: bool,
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
    pub avg_fps_x100: u32,
    pub last_video_us: u64,
    pub last_audio_us: u64,
    pub mvex_vec_ops_total: u64,
    pub mvex_idct_blocks_total: u64,
    pub mvex_pixels_total: u64,
    pub mvex_audio_samples_total: u64,
    pub card_file_bytes: u64,
    pub vu_peak_l: i32,
    pub vu_rms_l: i32,
    pub spectrum_bins: [u16; 64],
    pub status_text: String,
}

pub struct ShmClient {
    base: *mut u8,
    _file: std::fs::File,
}

unsafe impl Send for ShmClient {}
unsafe impl Sync for ShmClient {}

impl ShmClient {
    pub fn open() -> Result<Self, String> {
        let file = OpenOptions::new()
            .read(true)
            .write(true)
            .open(MVEX_SHM_PATH_HOST)
            .map_err(|e| format!("open {} failed: {}", MVEX_SHM_PATH_HOST, e))?;

        let ptr = unsafe {
            libc::mmap(
                ptr::null_mut(),
                MVEX_SHM_SIZE,
                libc::PROT_READ | libc::PROT_WRITE,
                libc::MAP_SHARED,
                file.as_raw_fd(),
                MVEX_SHM_OFFSET as libc::off_t,
            )
        };
        if ptr == libc::MAP_FAILED {
            return Err("mmap /dev/shm/phi-hostmem failed".into());
        }
        Ok(Self {
            base: ptr as *mut u8,
            _file: file,
        })
    }

    #[inline]
    fn hdr(&self) -> *mut MvexShmHdr {
        unsafe { self.base.add(MVEX_OFF_CTRL) as *mut MvexShmHdr }
    }

    pub fn is_card_ready(&self) -> bool {
        unsafe {
            fence(Ordering::Acquire);
            let h = self.hdr();
            ptr::read_volatile(&(*h).magic) == MVEX_MAGIC
                && ptr::read_volatile(&(*h).card_ready) == 1
        }
    }

    pub fn wait_card_ready(&self, timeout: Duration) -> bool {
        let t0 = Instant::now();
        while t0.elapsed() < timeout {
            if self.is_card_ready() {
                return true;
            }
            std::thread::sleep(Duration::from_millis(20));
        }
        false
    }

    pub fn send_cmd(&self, kind: u32, arg0: u64, arg1: u64, timeout: Duration) -> Result<i32, String> {
        if !self.is_card_ready() {
            return Err("KNC 7120A engine is not online".into());
        }
        unsafe {
            let h = self.hdr();
            let cur = ptr::read_volatile(&(*h).cmd_seq);
            let next = cur.wrapping_add(1);
            ptr::write_volatile(&mut (*h).cmd_kind, kind);
            ptr::write_volatile(&mut (*h).cmd_flags, 0);
            ptr::write_volatile(&mut (*h).cmd_arg0, arg0);
            ptr::write_volatile(&mut (*h).cmd_arg1, arg1);
            fence(Ordering::Release);
            ptr::write_volatile(&mut (*h).cmd_seq, next);

            let t0 = Instant::now();
            while ptr::read_volatile(&(*h).cmd_ack_seq) != next {
                if t0.elapsed() > timeout {
                    return Err(format!("KNC command {} timed out", kind));
                }
                std::thread::sleep(Duration::from_micros(250));
            }
            fence(Ordering::Acquire);
            Ok(ptr::read_volatile(&(*h).cmd_status))
        }
    }

    pub fn set_params(&self, p: &MvexParams) -> Result<(), String> {
        unsafe {
            let h = self.hdr();
            ptr::write_volatile(&mut (*h).params, *p);
            fence(Ordering::Release);
        }
        let rc = self.send_cmd(MVEX_CMD_SET_PARAMS, 0, 0, Duration::from_secs(3))?;
        if rc != 0 {
            return Err(format!("SET_PARAMS rc={}", rc));
        }
        Ok(())
    }

    /// Streams raw file bytes from disk into KNC's 12 GiB GDDR5 VRAM without
    /// inspecting or decoding a single byte on the x86_64 host CPU.
    pub fn load_file<P: AsRef<Path>>(&self, path: P) -> Result<u64, String> {
        let mut f = std::fs::File::open(path.as_ref())
            .map_err(|e| format!("open {}: {}", path.as_ref().display(), e))?;
        let meta = f.metadata().map_err(|e| e.to_string())?;
        let total = meta.len();
        if total == 0 {
            return Err("file is empty".into());
        }

        let rc = self.send_cmd(MVEX_CMD_LOAD_BEGIN, total, 0, Duration::from_secs(10))?;
        if rc != 0 {
            return Err(format!("KNC LOAD_BEGIN failed (rc={})", rc));
        }

        let stage_ptr = unsafe { self.base.add(MVEX_OFF_STAGE) };
        let mut offset: u64 = 0;
        let chunk_cap = MVEX_STAGE_CAP;
        while offset < total {
            let want = ((total - offset) as usize).min(chunk_cap);
            let slice = unsafe { std::slice::from_raw_parts_mut(stage_ptr, want) };
            let mut got = 0usize;
            while got < want {
                let n = f.read(&mut slice[got..]).map_err(|e| e.to_string())?;
                if n == 0 {
                    break;
                }
                got += n;
            }
            if got == 0 {
                break;
            }
            fence(Ordering::Release);
            let rc = self.send_cmd(MVEX_CMD_LOAD_CHUNK, offset, got as u64, Duration::from_secs(15))?;
            if rc != 0 {
                return Err(format!("KNC LOAD_CHUNK failed at {} (rc={})", offset, rc));
            }
            offset += got as u64;
        }

        let rc = self.send_cmd(MVEX_CMD_LOAD_COMMIT, 0, 0, Duration::from_secs(60))?;
        if rc != 0 {
            return Err(format!("KNC LOAD_COMMIT failed (rc={})", rc));
        }
        // Reset host audio read pointer to match card write pointer
        unsafe {
            let h = self.hdr();
            let wb = ptr::read_volatile(&(*h).audio_write_byte);
            ptr::write_volatile(&mut (*h).audio_read_byte, wb);
            fence(Ordering::Release);
        }
        Ok(total)
    }

    pub fn snapshot(&self) -> TelemetrySnapshot {
        unsafe {
            fence(Ordering::Acquire);
            let h = self.hdr();
            let ready = ptr::read_volatile(&(*h).magic) == MVEX_MAGIC
                && ptr::read_volatile(&(*h).card_ready) == 1;
            let mut spec = [0u16; 64];
            for i in 0..64 {
                spec[i] = ptr::read_volatile(&(*h).spectrum_bins[i]);
            }
            let mut txt = [0u8; 128];
            for i in 0..128 {
                txt[i] = ptr::read_volatile(&(*h).status_text[i]);
            }
            let end = txt.iter().position(|&b| b == 0).unwrap_or(128);
            let status_text = String::from_utf8_lossy(&txt[..end]).into_owned();

            TelemetrySnapshot {
                card_ready: ready,
                card_pid: ptr::read_volatile(&(*h).card_pid),
                heartbeat: ptr::read_volatile(&(*h).card_heartbeat),
                active_threads: ptr::read_volatile(&(*h).active_threads),
                isa_x87_count: ptr::read_volatile(&(*h).isa_x87_count),
                isa_illegal_count: ptr::read_volatile(&(*h).isa_illegal_count),
                vram_budget_bytes: ptr::read_volatile(&(*h).vram_budget_bytes),
                vram_used_bytes: ptr::read_volatile(&(*h).vram_used_bytes),
                vram_cached_frames: ptr::read_volatile(&(*h).vram_cached_frames),
                play_state: ptr::read_volatile(&(*h).play_state),
                media_fmt: ptr::read_volatile(&(*h).media_fmt),
                has_video: ptr::read_volatile(&(*h).has_video) != 0,
                has_audio: ptr::read_volatile(&(*h).has_audio) != 0,
                src_w: ptr::read_volatile(&(*h).src_w),
                src_h: ptr::read_volatile(&(*h).src_h),
                out_w: ptr::read_volatile(&(*h).out_w),
                out_h: ptr::read_volatile(&(*h).out_h),
                fps_num: ptr::read_volatile(&(*h).fps_num),
                fps_den: ptr::read_volatile(&(*h).fps_den),
                audio_src_rate: ptr::read_volatile(&(*h).audio_src_rate),
                audio_src_ch: ptr::read_volatile(&(*h).audio_src_ch),
                audio_src_bits: ptr::read_volatile(&(*h).audio_src_bits),
                total_frames: ptr::read_volatile(&(*h).total_frames),
                cur_frame: ptr::read_volatile(&(*h).cur_frame),
                total_duration_ms: ptr::read_volatile(&(*h).total_duration_ms),
                cur_pos_ms: ptr::read_volatile(&(*h).cur_pos_ms),
                avg_fps_x100: ptr::read_volatile(&(*h).avg_fps_x100),
                last_video_us: ptr::read_volatile(&(*h).last_video_us),
                last_audio_us: ptr::read_volatile(&(*h).last_audio_us),
                mvex_vec_ops_total: ptr::read_volatile(&(*h).mvex_vec_ops_total),
                mvex_idct_blocks_total: ptr::read_volatile(&(*h).mvex_idct_blocks_total),
                mvex_pixels_total: ptr::read_volatile(&(*h).mvex_pixels_total),
                mvex_audio_samples_total: ptr::read_volatile(&(*h).mvex_audio_samples_total),
                card_file_bytes: ptr::read_volatile(&(*h).card_file_bytes),
                vu_peak_l: ptr::read_volatile(&(*h).vu_peak_l_milli),
                vu_rms_l: ptr::read_volatile(&(*h).vu_rms_l_milli),
                spectrum_bins: spec,
                status_text,
            }
        }
    }

    #[inline]
    pub fn latest_video_seq(&self) -> u64 {
        unsafe {
            fence(Ordering::Acquire);
            ptr::read_volatile(&(*self.hdr()).video_latest_seq)
        }
    }

    #[inline]
    pub fn play_state(&self) -> u32 {
        unsafe {
            fence(Ordering::Acquire);
            ptr::read_volatile(&(*self.hdr()).play_state)
        }
    }

    /// Peeks the header of the latest KNC video slot without copying pixels.
    pub fn peek_latest_video_hdr(&self, last_seq: u64) -> Option<MvexVideoSlotHdr> {
        unsafe {
            fence(Ordering::Acquire);
            let h = self.hdr();
            let seq = ptr::read_volatile(&(*h).video_latest_seq);
            if seq == 0 || seq == last_seq {
                return None;
            }
            let slot = (seq as usize) % MVEX_VIDEO_SLOTS;
            let slot_ptr = self.base.add(MVEX_OFF_VIDEO_RING + slot * MVEX_VIDEO_SLOT_SIZE);
            let sh = ptr::read_volatile(slot_ptr as *const MvexVideoSlotHdr);
            if sh.seq != seq || sh.width == 0 || sh.height == 0 || sh.stride == 0 {
                return None;
            }
            Some(sh)
        }
    }

    /// Copies the tightly packed RGBA8888 pixels of `seq` straight out of `/dev/shm/phi-hostmem`
    /// into `dst_tight` (e.g. a mapped OpenGL PBO), verifying tear-free ring coherence.
    pub fn copy_video_into_slice(&self, seq: u64, dst_tight: &mut [u8]) -> Option<MvexVideoSlotHdr> {
        unsafe {
            fence(Ordering::Acquire);
            let h = self.hdr();
            let slot = (seq as usize) % MVEX_VIDEO_SLOTS;
            let slot_ptr = self.base.add(MVEX_OFF_VIDEO_RING + slot * MVEX_VIDEO_SLOT_SIZE);
            let sh = ptr::read_volatile(slot_ptr as *const MvexVideoSlotHdr);
            if sh.seq != seq || sh.width == 0 || sh.height == 0 || sh.stride == 0 {
                return None;
            }
            let row_bytes = (sh.width as usize) * 4;
            let tight_bytes = row_bytes * (sh.height as usize);
            if dst_tight.len() != tight_bytes {
                return None;
            }
            let pix_ptr = slot_ptr.add(MVEX_VIDEO_HDR_SIZE);
            if sh.stride as usize == row_bytes {
                ptr::copy_nonoverlapping(pix_ptr, dst_tight.as_mut_ptr(), tight_bytes);
            } else {
                for y in 0..(sh.height as usize) {
                    let src_row = pix_ptr.add(y * (sh.stride as usize));
                    let dst_row = dst_tight.as_mut_ptr().add(y * row_bytes);
                    ptr::copy_nonoverlapping(src_row, dst_row, row_bytes);
                }
            }
            fence(Ordering::Acquire);
            let latest_after = ptr::read_volatile(&(*h).video_latest_seq);
            if latest_after.wrapping_sub(seq) >= (MVEX_VIDEO_SLOTS as u64) {
                return None; // slot wrapped during copy; caller retries on next frame
            }
            Some(sh)
        }
    }

    /// Reads the latest ready-to-present RGBA8888 frame produced by KNC into `dst_rgba`.
    /// Returns `Some(header)` only when a newer frame than `last_seq` is ready.
    pub fn fetch_latest_video(
        &self,
        last_seq: u64,
        dst_rgba: &mut Vec<u8>,
    ) -> Option<MvexVideoSlotHdr> {
        let sh = self.peek_latest_video_hdr(last_seq)?;
        let tight_bytes = (sh.width as usize) * (sh.height as usize) * 4;
        if dst_rgba.len() != tight_bytes {
            dst_rgba.resize(tight_bytes, 0);
        }
        self.copy_video_into_slice(sh.seq, dst_rgba.as_mut_slice())
    }

    /// Reads raw 48 kHz stereo `i16` PCM bytes straight out of the KNC PCIe audio ring.
    pub fn read_audio_i16(&self, out: &mut [i16]) -> usize {
        unsafe {
            let h = self.hdr();
            fence(Ordering::Acquire);
            let wbyte = ptr::read_volatile(&(*h).audio_write_byte);
            let rbyte = ptr::read_volatile(&(*h).audio_read_byte);
            if wbyte <= rbyte {
                return 0;
            }
            let avail_bytes = (wbyte - rbyte) as usize;
            let want_bytes = out.len() * 2;
            let take_bytes = avail_bytes.min(want_bytes) & !3usize; // whole stereo frames (4B)
            if take_bytes == 0 {
                return 0;
            }
            let ring_ptr = self.base.add(MVEX_OFF_AUDIO_RING);
            let off = (rbyte as usize) & MVEX_AUDIO_RING_MASK;
            let dst_u8 = out.as_mut_ptr() as *mut u8;
            if off + take_bytes <= MVEX_AUDIO_RING_BYTES {
                ptr::copy_nonoverlapping(ring_ptr.add(off), dst_u8, take_bytes);
            } else {
                let first = MVEX_AUDIO_RING_BYTES - off;
                ptr::copy_nonoverlapping(ring_ptr.add(off), dst_u8, first);
                ptr::copy_nonoverlapping(ring_ptr, dst_u8.add(first), take_bytes - first);
            }
            fence(Ordering::Release);
            ptr::write_volatile(&mut (*h).audio_read_byte, rbyte + take_bytes as u64);
            take_bytes / 2
        }
    }
}

impl Drop for ShmClient {
    fn drop(&mut self) {
        unsafe {
            libc::munmap(self.base as *mut libc::c_void, MVEX_SHM_SIZE);
        }
    }
}
