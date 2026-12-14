//! Thin raw-PCM audio sink via `cpal` (PipeWire/PulseAudio/ALSA).
//! Performs ZERO audio DSP, ZERO resampling, ZERO EQ, ZERO gain: it copies
//! ready-to-play 48 kHz stereo `i16` samples produced by KNC 512-bit MVEX
//! straight from `/dev/shm/phi-hostmem` into the audio device callback.

use std::sync::Arc;
use cpal::traits::{DeviceTrait, HostTrait, StreamTrait};
use cpal::{SampleFormat, Stream, StreamConfig};

use crate::proto::{MVEX_AUDIO_OUT_CH, MVEX_AUDIO_OUT_RATE, MVEX_STATE_PLAYING};
use crate::shm_client::ShmClient;

pub struct AudioPresenter {
    _stream: Option<Stream>,
    pub backend_info: String,
}

impl AudioPresenter {
    pub fn start(shm: Arc<ShmClient>) -> Self {
        let host = cpal::default_host();
        let Some(device) = host.default_output_device() else {
            return Self {
                _stream: None,
                backend_info: "No audio output device".into(),
            };
        };
        let dev_name = device.name().unwrap_or_else(|_| "default".into());
        let cfg = StreamConfig {
            channels: MVEX_AUDIO_OUT_CH,
            sample_rate: cpal::SampleRate(MVEX_AUDIO_OUT_RATE),
            buffer_size: cpal::BufferSize::Default,
        };

        // Prefer native i16 stream if supported; fall back to f32 pass-through copy
        let prefer_i16 = device
            .supported_output_configs()
            .ok()
            .map(|mut cfgs| cfgs.any(|c| c.sample_format() == SampleFormat::I16))
            .unwrap_or(false);

        let stream_res = if prefer_i16 {
            let shm_c = shm.clone();
            device.build_output_stream(
                &cfg,
                move |data: &mut [i16], _| {
                    if shm_c.play_state() != MVEX_STATE_PLAYING {
                        for s in data.iter_mut() {
                            *s = 0;
                        }
                        return;
                    }
                    let got = shm_c.read_audio_i16(data);
                    for s in &mut data[got..] {
                        *s = 0;
                    }
                },
                |err| eprintln!("[MVEX-UI audio] {}", err),
                None,
            )
        } else {
            let shm_c = shm.clone();
            let mut scratch = vec![0i16; 8192];
            device.build_output_stream(
                &cfg,
                move |data: &mut [f32], _| {
                    if shm_c.play_state() != MVEX_STATE_PLAYING {
                        for s in data.iter_mut() {
                            *s = 0.0;
                        }
                        return;
                    }
                    if scratch.len() < data.len() {
                        scratch.resize(data.len(), 0);
                    }
                    let got = shm_c.read_audio_i16(&mut scratch[..data.len()]);
                    for i in 0..got {
                        data[i] = (scratch[i] as f32) * (1.0 / 32768.0);
                    }
                    for s in &mut data[got..] {
                        *s = 0.0;
                    }
                },
                |err| eprintln!("[MVEX-UI audio] {}", err),
                None,
            )
        };

        match stream_res {
            Ok(s) => {
                let _ = s.play();
                Self {
                    _stream: Some(s),
                    backend_info: format!("{} (48 kHz stereo)", dev_name),
                }
            }
            Err(e) => Self {
                _stream: None,
                backend_info: format!("Audio init failed: {}", e),
            },
        }
    }
}
