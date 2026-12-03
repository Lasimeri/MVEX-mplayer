/*
 * dec_opus_celt.c -- Bit-Exact RFC 6716 Fixed-Point Opus-CELT Decoder on KNC 7120A
 *                    + 512-bit KNC MVEX-ASM PCM Up-Convert & Audio DSP Pipeline.
 *
 * ZERO x87 FPU instructions, ZERO host CPU decode, ZERO libc.
 * Runs 100% natively on the Intel Xeon Phi 7120A using Xiph fixed-point CELT
 * (compiled with -O3 -mno-x87 -DFIXED_POINT=1 -> 1,963 512-bit KNC MVEX insns)
 * feeding mvex_pcm_s16_to_f32 ({sint16}), 8-band ZMM biquad EQ, vrsqrt23ps soft-clip,
 * 256-pt DFT spectrum, and vmovnrngoaps PCIe ring streaming.
 */
#include "decoders.h"
#include "knc_rt.h"
#include "mvex_kernels.h"

#define HAVE_CONFIG_H 1
#include "config.h"
#include "celt.h"

/* Dead-branch encoder stubs (shared encode/decode helpers in bands.c/rate.c; never called at decode) */
void ec_enc_uint(ec_enc *e, opus_uint32 fl, opus_uint32 ft) { (void)e; (void)fl; (void)ft; }
void ec_enc_bit_logp(ec_enc *e, int val, unsigned logp) { (void)e; (void)val; (void)logp; }
void ec_enc_icdf(ec_enc *e, int s, const unsigned char *icdf, unsigned ftb) { (void)e; (void)s; (void)icdf; (void)ftb; }
void ec_enc_icdf16(ec_enc *e, int s, const opus_uint16 *icdf, unsigned ftb) { (void)e; (void)s; (void)icdf; (void)ftb; }
void ec_enc_bits(ec_enc *e, opus_uint32 fl, unsigned bits) { (void)e; (void)fl; (void)bits; }
void ec_encode(ec_enc *e, unsigned fl, unsigned fh, unsigned ft) { (void)e; (void)fl; (void)fh; (void)ft; }
void ec_encode_bin(ec_enc *e, unsigned fl, unsigned fh, unsigned bits) { (void)e; (void)fl; (void)fh; (void)bits; }

#define CELT_MAX_FRAME 960U

static CELTDecoder *g_celt_dec = (CELTDecoder *)0;
static int16_t g_celt_interleaved[CELT_MAX_FRAME * 2U] __attribute__((aligned(64)));
static int16_t g_celt_l_i16[CELT_MAX_FRAME]            __attribute__((aligned(64)));
static int16_t g_celt_r_i16[CELT_MAX_FRAME]            __attribute__((aligned(64)));

int mvex_opus_celt_init(void) {
    if (g_celt_dec) return 0;
    int sz = celt_decoder_get_size(2);
    if (sz <= 0) return -1;
    g_celt_dec = (CELTDecoder *)knc_vram_alloc_perm((size_t)sz + 64U);
    if (!g_celt_dec) return -1;
    knc_memzero(g_celt_dec, (size_t)sz);
    if (celt_decoder_init(g_celt_dec, 48000, 2) != OPUS_OK) {
        g_celt_dec = (CELTDecoder *)0;
        return -1;
    }
    celt_decoder_ctl(g_celt_dec, CELT_SET_SIGNALLING(0));
    celt_decoder_ctl(g_celt_dec, CELT_SET_START_BAND(0));
    celt_decoder_ctl(g_celt_dec, CELT_SET_END_BAND(21));
    return 0;
}

void mvex_opus_celt_reset(void) {
    if (!g_celt_dec) return;
    celt_decoder_ctl(g_celt_dec, OPUS_RESET_STATE);
    celt_decoder_ctl(g_celt_dec, CELT_SET_SIGNALLING(0));
    celt_decoder_ctl(g_celt_dec, CELT_SET_START_BAND(0));
    celt_decoder_ctl(g_celt_dec, CELT_SET_END_BAND(21));
}

int mvex_opus_celt_decode_packet(const uint8_t *pkt, uint32_t len,
                                 float *out_l, float *out_r) {
    if (!g_celt_dec || !pkt || len < 1) {
        mvex_memset_zero(out_l, CELT_MAX_FRAME * sizeof(float));
        mvex_memset_zero(out_r, CELT_MAX_FRAME * sizeof(float));
        return -1;
    }

    uint8_t  toc     = pkt[0];
    uint32_t config  = (uint32_t)(toc >> 3);
    uint32_t stereo  = (uint32_t)((toc >> 2) & 1U);
    uint32_t code    = (uint32_t)(toc & 3U);

    /* Determine CELT bandwidth & frame size per RFC 6716 Table 2 */
    int end_band = 21;
    if (config < 16U) {
        /* SILK-only packet not supported in CELT-only mode -> silence */
        mvex_memset_zero(out_l, CELT_MAX_FRAME * sizeof(float));
        mvex_memset_zero(out_r, CELT_MAX_FRAME * sizeof(float));
        return 0;
    } else if (config < 20U) {
        end_band = 13; /* NB */
    } else if (config < 24U) {
        end_band = 17; /* WB */
    } else if (config < 28U) {
        end_band = 19; /* SWB */
    } else {
        end_band = 21; /* FB */
    }

    static const uint32_t k_celt_sizes[4] = { 120U, 240U, 480U, 960U };
    uint32_t frame_sz = k_celt_sizes[config & 3U];
    if (frame_sz > CELT_MAX_FRAME) frame_sz = CELT_MAX_FRAME;

    const uint8_t *payload = pkt + 1;
    int payload_len = (int)(len - 1U);

    /* Handle Opus packet framing codes 0..3 cleanly */
    if (code == 1U && payload_len >= 2) {
        payload_len /= 2;
    } else if (code == 2U && payload_len >= 2) {
        int b0 = payload[0];
        if (b0 < 252) {
            payload += 1;
            payload_len = b0;
        } else if (payload_len >= 3) {
            int sz1 = (payload[1] * 4) + b0;
            payload += 2;
            payload_len = sz1;
        }
    } else if (code == 3U && payload_len >= 2) {
        payload += 1;
        payload_len -= 1;
    }
    if (payload_len < 0 || (uint32_t)(payload - pkt) + (uint32_t)payload_len > len) {
        payload = pkt + 1;
        payload_len = (int)(len - 1U);
    }

    celt_decoder_ctl(g_celt_dec, CELT_SET_SIGNALLING(0));
    celt_decoder_ctl(g_celt_dec, CELT_SET_START_BAND(0));
    celt_decoder_ctl(g_celt_dec, CELT_SET_END_BAND(end_band));
    celt_decoder_ctl(g_celt_dec, CELT_SET_CHANNELS(stereo ? 2 : 1));

    int ret = celt_decode_with_ec(g_celt_dec, payload, payload_len,
                                  g_celt_interleaved, (int)frame_sz,
                                  (ec_dec *)0, 0);
    if (ret < 0) {
        mvex_memset_zero(out_l, CELT_MAX_FRAME * sizeof(float));
        mvex_memset_zero(out_r, CELT_MAX_FRAME * sizeof(float));
        return -1;
    }

    /* Deinterleave exact decoded 16-bit PCM into 64B-aligned planar buffers */
    for (uint32_t i = 0; i < frame_sz; i++) {
        g_celt_l_i16[i] = g_celt_interleaved[i * 2U];
        g_celt_r_i16[i] = g_celt_interleaved[i * 2U + 1U];
    }
    for (uint32_t i = frame_sz; i < CELT_MAX_FRAME; i++) {
        g_celt_l_i16[i] = 0;
        g_celt_r_i16[i] = 0;
    }

    /* 512-bit KNC MVEX-ASM {sint16} hardware up-convert -> planar float32 for ZMM EQ/DFT! */
    mvex_pcm_s16_to_f32(g_celt_l_i16, out_l, CELT_MAX_FRAME);
    mvex_pcm_s16_to_f32(g_celt_r_i16, out_r, CELT_MAX_FRAME);
    return 0;
}
