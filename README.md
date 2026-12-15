# MVEX-mplayer (Pure 512-bit Intel Xeon Phi KNC Media Player)

From-scratch media player built in hand-written & metaprogram-synthesized **512-bit KNC MVEX assembly** + `-nostdlib` freestanding C11 on an **Intel Xeon Phi 7120A (Knights Corner)** coprocessor (`0000:2f:00.0`, 61 cores / 244 threads, hard-capped at `<= 4.00 GiB` GDDR5 VRAM), paired with a thin **Rust (`egui` + `glow` + `winit` + `cpal`)** desktop frontend that performs **ZERO host x86_64 media decoding or DSP**.

Supports **from-scratch ITU-T H.265 HEVC (8-bit Main & 10-bit Main 10)**, **from-scratch ETSI TS 102 114 DTS Core (5.1 -> stereo QMF)**, **VP9 Profile 0**, **RFC 6716 Opus-CELT**, **FLAC**, **WAV**, **Y4M**, **MJPEG/AVI**, **JPEG**, **BMP**, and **PPM** with **ZERO external decoder clones** and **ZERO transcoding**.

## Strict Challenge Invariants (Verified on 7120A Silicon)
- **Zero x87 KNC instructions**: `0` x87 FPU (`0xD8..0xDF`, `0x9B`) instructions in `build/mvex-mplayer-knc` (`1,093,744 B`, non-PIE static ELF64 with `0` `.rela.dyn` relocations).
- **Zero illegal/SSE/AVX/EVEX/CMOV instructions**: `0` illegal and `0` suspect instructions across all `167,017` decoded `.text` instructions.
- **13,941 512-bit MVEX (`0x62`) + 255 KNC `k`-mask instructions** verified by dual-layer audit (`phi-isa-audit` + `tools/mvex_audit.c` with exact 1-to-1 instruction count parity).
- **Zero host CPU media processing**: `ldd ui/target/release/mvex-mplayer-ui` links only `libasound`, `libgcc_s`, `libm`, `libc` (zero ffmpeg/hevc/dca/vpx/opus/flac/jpeg libraries). Host streams raw file bytes into KNC GDDR5 and presents KNC-produced `SRGB8_ALPHA8` textures via zero-copy mapped OpenGL PBOs (`GL_PIXEL_UNPACK_BUFFER`) + 48 kHz int16 PCM straight from PCIe shared memory (`/dev/shm/phi-hostmem` <-> `/dev/phihost` at `[1024, 1280) MiB`).
- **Hard `<= 4.00 GiB` GDDR5 VRAM Ceiling**: `MVEX_VRAM_BUDGET_BYTES = 4 GiB` (`knc_vram_init`), with live `SYS_sysinfo` probing and `SYS_madvise(MADV_DONTNEED)` reload reclamation (`99.94%` reclaimed across reloads; peak measured Card 0 `VmHWM = 3.78 GiB <= 4.00 GiB`).

## Measured Ground-Truth Benchmarks (Intel Xeon Phi 7120A, 61C/244T @ 1.238 GHz)
- **ISA Audit (`make audit`)**: `167,017` instructions -> **`13,941` 512-bit MVEX + `255` `k`-mask**, **`0` x87**, **`0` illegal**, **`0` suspect**, **`0` relocations**.
- **Thread Topology (All `61/61` Physical Cores)**:
  - Core `0` (`1` thread): Non-blocking command / Opus-CELT & DTS Core audio (ring-occupancy paced) / Audio-Master PLL microsecond pre-staged flip loop (cancels KNC `-4,335 ppm` clock skew against host 48 kHz DAC).
  - Cores `1..12` (`24` threads, 2T/core): 512-bit MVEX 2D bilinear `[3/4, 1/4]` YUV420 (8-bit & 10-bit) -> RGBA8888 with fused direct-to-PCIe `vmovnrngoaps` (`11.92..12.61 ms` at native 4K, skipping 99.6 MiB GDDR5/PCIe bounce), FX, `vgatherdps` Scale, and 60 FPS visualizer.
  - Cores `13..60` (`48` physical decode cores):
    - **MKV HEVC**: Up to `24 x 2-core` Pairing-B teams (`Core A: CABAC + Chroma` || `Core B: Luma + DBF/SAO` L2-local) or dynamic `16 x 3-core` teams (`Core A: CABAC solo` || `Core B: Luma + DBF/SAO` || `Core C: Chroma solo`) with KNC native `delay $256` SMT yield and staggered Little's-Law free-list GDDR5 frame pool.
    - **WebM VP9**: `12 x 4-core` teams (`4`-tile parallel decode + `4`-slice parallel vertical/horizontal 512-bit MVEX loop filter).
- **From-Scratch HEVC Main (8-bit) & Main 10 (10-bit) + 24-Kernel 512-bit MVEX Suite**:
  - **Bit-Exactness**: `10/10` oracle frames (`124,416,000` samples across 4K 10-bit `F1` & 4K 8-bit `F2`, **`0` diffs**, `PSNR = inf`, exact 64-bit FNV-1a parity on 7120A silicon) + `34/34` MVEX unit tests (`err=0`).
  - **Single-Team Speedup on Real 7120A (30-frame 4K GOP, `137 MiB`/team, `mism=0`)**:
    - `F1` 4K 10-bit Main 10 (`GOP 90..119`): Pure C `69,982 ms` -> Pairing B `10,643 ms` (`2.81 FPS/team`, `6.58x`) -> `3C` **`10,070 ms` (`2.97 FPS/team`, `6.95x` over C!)**.
    - `F2` 4K 8-bit Main (`GOP 120..149`): Pure C `71,311 ms` -> Pairing B **`9,432 ms` (`3.18 FPS/team`, `7.56x` over C!)**.
  - **Live End-to-End Hardware Playback under Strict `<= 4.00 GiB` VRAM Ceiling**:
    - `Ambient Glow ... .SVP.mkv` (`660 MiB`, `1080p` HEVC I+P+B @ `117.65 fps` + Opus): **`117.39 FPS`**, `fgap_max=1`, **`skips>1=0`**, `wall_dt p50=8.62 / p99=8.67 / max=9.32 ms`, `stage_us=3.26 ms`, `aud_ring=[23,040..34,556] B`, `zero_hits=0`, **`VmHWM = 3,968,784 kB (3.78 GiB <= 4.00 GiB)`**.
    - `[OhYxV0CL3r0]_4K_chr2.mkv` (`533 MiB`, `3840x2160` 10-bit HEVC Main 10 + Opus): **`36.40 FPS`** (`15` 3C teams = `45` decode cores + `111` 4K pool slots), `wall_dt p50=16.63 ms`, direct-NT 4K `stage_us=12.61 ms`, `Opus DSP=1,323 us`, `aud_ring=[8,784..34,556] B`, `zero_hits=0`, **`VmHWM = 3,962,588 kB (3.78 GiB <= 4.00 GiB)`**.
    - *(Uncapped pre-reboot 4K verification `task-1690`: `F1` 4K 10-bit `43.00 FPS`, `F2` 4K 8-bit + DTS 5.1 `51.00 FPS`, `DTS DSP=764 us`, `zero_hits=0`.)*
- **From-Scratch ETSI TS 102 114 DTS Core + 512-bit MVEX 32-Subband QMF**:
  - `62` Kraft-verified Huffman codebooks (`tools/gen_dca_tables.c`), pure 64-bit Q5 fixed-point subband decode (`knc/src/dec_dts.c`), 512-bit MVEX 512-tap QMF synthesis + 5.1->stereo downmix (`knc/asm/mvex_dca.S`, `75.4%` vector ratio).
  - Real 7120A parity vs `ffmpeg` (5.00 s of `F2` 5.1 DTS): **`361 us/packet` (`29.5x` real-time on 1 core)**, **`rL=0.999999, rR=0.999999, snrL=58.76 dB, snrR=59.63 dB`**.
- **VP9 1080p60 + Opus-CELT (`Ambient Glow.webm`, `99.3 MiB`, `<= 4.00 GiB`)**:
  - **`59.59 FPS`** (`60.00 FPS` live desktop PLL lock), `fgap_max=1`, **`skips>1=0`**, `wall_dt p50=16.75 / p95=16.83 / p99=17.21 ms`, `aud_ring=[23,040..34,556] B`, `zero_hits=0`, **`VmHWM = 3,762,872 kB (3.59 GiB <= 4.00 GiB)`**.
  - 2D Bilinear BT.709 color accuracy vs `ffmpeg`: **`PSNR = 64.64 dB`** (`F00120`), **`60.31 dB`** (`F01560`), **`55.54 dB`** (`F02488`); 10-bit bilinear NT: **`71.47 dB`**.
- **Bit-Exact RFC 6716 Opus-CELT (`best_corr = 0.999999`, `1.26 ms/pkt`) & FLAC Lossless + 8-Band MVEX EQ (`632.8 us` visualizer, `225 us` EQ DSP)**.

## Architecture
- **KNC Engine (`build/mvex-mplayer-knc`, `1.04 MiB` non-PIE static `-nostdlib`)**:
  - `knc/runtime/`: Raw Linux syscall runtime (`openat`, `mmap`, `munmap`, `madvise`, `clone`, `futex`, `sched_setaffinity`, `clock_gettime`, `nanosleep`, `sysinfo`), hard `<= 4.0 GiB` GDDR5 arena allocator with `MADV_DONTNEED` reload reclamation, 24-thread MVEX presentation pool (cores `1..12`).
  - `knc/asm/`: Hand-written & metaprogram-synthesized 512-bit KNC MVEX-ASM kernels:
    - `mvex_hevc.S` (synthesized & orthogonality-checked by `tools/gen_mvex_hevc.c`): 25 pure 512-bit MVEX HEVC kernels -- 8-tap qpel & 4-tap epel MC (`copy/h/v/hv`), 1-ZMM `idst4`/`idct4` & `idct8/16/32_add`, in-register transpose `dbf_{h,v}_luma16` & 16-lane UV `dbf_{h,v}_chroma8_uv`, `sao_{bo,eo}_row`, `intra_{dc,planar,ang_v,ang_h}`, and `pack_u16_to_u8` / `pack_u10_to_u8` / lossless 10-bit `3-in-4B` pack+unpack.
    - `mvex_dca.S`: 512-bit MVEX 32-subband 512-tap QMF synthesis (`mvex_dca_qmf32_synth`) + 5.1->stereo downmix (`mvex_dca_downmix_51_to_stereo`).
    - `mvex_video.S`: 4 auto-detected ITU color matrices, zero-spill 2D bilinear `[3/4, 1/4]` 8-bit & 10-bit YUV420->RGBA8888 (GDDR5 + fused direct-to-PCIe `vmovnrngoaps`), `vlog2ps` + `S8.24` `vexp223ps` gamma, `vgatherdps` scaler, 3x3 FX, 60 FPS neon visualizer.
    - `mvex_mem.S`, `mvex_idct.S`, `mvex_audio.S`, `mvex_celt.S`, `mvex_vp9.S`, `mvex_vp9_lf.S`.
  - `knc/hevc/` + `knc/src/` + `knc/vp9/` + `knc/opus/`: From-scratch HEVC Main & Main 10 decoder (`hevc_nal.c`, `hevc_cabac.c`, `hevc_mvs.c`, `hevc_dsp.c`, `hevc_slice.c`, `hevc_tables.c`), multi-team scheduler (`dec_mkv_hevc.c`), ETSI DTS Core (`dec_dts.c`, `dca_tables.c`), EBML/MKV/WebM demuxer (`demux_webm.c`), VP9 Profile 0 (`dec_webm_vp9.c`), Opus-CELT, FLAC, JPEG/WAV/Y4M/BMP/PPM.
- **Host UI (`ui/target/release/mvex-mplayer-ui`)**:
  - Calibrated `GL_SRGB8_ALPHA8` OpenGL `egui` + `glow` frontend with linear-light mipmaps, dithering, 0x MSAA, double-buffered mapped PBO DMA from `/dev/shm/phi-hostmem`, `WaitUntil` pacing, `cpal` 48 kHz audio sink, and automatic KNC daemon shutdown (`MVEX_CMD_SHUTDOWN` + launcher `trap`) on window close.

## Build, Audit, Deploy & Run
```bash
cd /media/1TB-NVMe/MVEX-mplayer
make all          # Generates tables & MVEX ASM, compiles KNC ELF64, runs dual ISA + 0-reloc audit, builds Rust UI
make deploy       # Audits, uploads to 7120A via phictl, starts daemon on card 0 (<= 4.0 GiB VRAM cap)
./scripts/run-player.sh "/home/lasimeri/Documents/【東方MV】超最終鬼畜妹フランドール・S【ビートまりお×まろん】 [OhYxV0CL3r0]_4K_chr2.mkv"
```
