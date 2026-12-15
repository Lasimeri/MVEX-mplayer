/*
 * knc/src/dec_dts.c -- From-Scratch ETSI TS 102 114 DTS Coherent Acoustics Core Decoder.
 *
 * Strictly ZERO libc, ZERO x87, ZERO scalar float instructions, ZERO external codecs.
 * All bitstream parsing, O(1) L1+trie Huffman decoding (62 ETSI tables), block codes,
 * NFE, dequantization, HF-VQ, 4-tap Inverse ADPCM, Joint Intensity, and Sum/Diff run
 * in exact 64-bit/32-bit Q5 fixed-point integer arithmetic.
 * 32-Subband 512-tap QMF Synthesis + 5.1->Stereo Downmix run strictly in 512-bit KNC
 * MVEX-ASM (`mvex_dca_qmf32_synth`, `mvex_dca_downmix_51_to_stereo`).
 */
#ifndef DCA_HOST_TEST
#include "decoders.h"
#include "knc_rt.h"
#include "mvex_kernels.h"
#define DCA_COPY_PCM(dst, src, bytes) mvex_memcpy_aligned((dst), (src), (bytes))
#else
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define knc_memzero(p, n) memset((p), 0, (n))
#define DCA_COPY_PCM(dst, src, bytes) memcpy((dst), (src), (bytes))
#endif

#include "dca_tables.h"

#define DCA_MAX_CH       6U
#define DCA_MAX_SUBBAND  32U
#define DCA_MAX_SAMP     32U  /* max 4 subsubframes x 8 samples */

struct dca_bs {
    const uint8_t *buf;
    uint32_t       bit_pos;
    uint32_t       bit_len;
};

static inline uint32_t bs_get(struct dca_bs *b, uint32_t n) {
    if (n == 0U) return 0U;
    uint32_t pos = b->bit_pos;
    if (pos + n > b->bit_len) {
        b->bit_pos = b->bit_len;
        return 0U;
    }
    uint32_t byte_i = pos >> 3;
    uint32_t bit_o  = pos & 7U;
    uint64_t acc = 0ULL;
    uint32_t bytes_left = (b->bit_len >> 3) - byte_i;
    uint32_t take = (bytes_left >= 5U) ? 5U : bytes_left;
    for (uint32_t i = 0; i < take; i++) {
        acc = (acc << 8) | (uint64_t)b->buf[byte_i + i];
    }
    acc <<= (5U - take) * 8U;
    b->bit_pos = pos + n;
    return (uint32_t)((acc >> (40U - bit_o - n)) & ((1ULL << n) - 1ULL));
}

static inline int32_t bs_get_signed(struct dca_bs *b, uint32_t n) {
    uint32_t v = bs_get(b, n);
    uint32_t sh = 32U - n;
    return ((int32_t)(v << sh)) >> sh;
}

static inline uint32_t bs_peek24(const struct dca_bs *b) {
    uint32_t pos = b->bit_pos;
    if (pos >= b->bit_len) return 0U;
    uint32_t byte_i = pos >> 3;
    uint32_t bit_o  = pos & 7U;
    uint32_t bytes_left = (b->bit_len >> 3) - byte_i;
    uint64_t acc = 0ULL;
    uint32_t take = (bytes_left >= 4U) ? 4U : bytes_left;
    for (uint32_t i = 0; i < take; i++) {
        acc = (acc << 8) | (uint64_t)b->buf[byte_i + i];
    }
    acc <<= (4U - take) * 8U;
    return (uint32_t)((acc >> (8U - bit_o)) & 0xFFFFFFU);
}

static inline int32_t bs_get_huff(struct dca_bs *b, int book_idx) {
    const struct dca_huff_book *bk = &dca_huff_books[book_idx];
    uint32_t bits24 = bs_peek24(b);
    int16_t e = bk->l1[bits24 >> 16];
    if (e > 0) {
        b->bit_pos += (uint32_t)(e & 15);
        return (int32_t)(e >> 4) - 128;
    }
    if (e < 0) {
        int node = (int)(-e) - 1;
        uint32_t base = bk->trie_offset;
        uint32_t step = 8U;
        while (step < 24U) {
            uint32_t dir = (bits24 >> (23U - step)) & 1U;
            step++;
            int16_t ch = dca_huff_trie[base + (uint32_t)node][dir];
            if (ch < 0) {
                b->bit_pos += step;
                return (int32_t)(-ch - 1) - 128;
            }
            node = ch;
        }
    }
    b->bit_pos += 1U;
    return 0;
}

/* Exact Q4 representations of ETSI Table 5-27: 1.0, 1.125, 1.25, 1.4375 */
static const uint8_t g_adj_q4[4]     = { 16U, 18U, 20U, 23U };
static const uint8_t g_blk_bits[7]   = {  7U, 10U, 12U, 13U, 15U, 17U, 19U };
static const uint8_t g_blk_levels[7] = {  3U,  5U,  7U,  9U, 13U, 17U, 25U };
static const uint8_t g_max_sel[10]   = {  1U,  3U,  3U,  3U,  3U,  7U,  7U, 7U, 7U, 7U };

/* Persistent DTS Core decoder state (64B aligned for 512-bit MVEX QMF!) */
struct dca_core_state {
    float    qmf_hist_x[DCA_MAX_CH][512] __attribute__((aligned(64)));
    float    qmf_hist_z[DCA_MAX_CH][64]  __attribute__((aligned(64)));
    uint32_t qmf_head[DCA_MAX_CH];
    int32_t  adpcm_hist[DCA_MAX_CH][DCA_MAX_SUBBAND][4];

    /* Per-subframe Q5 int32 subbands & float32 PCM output (64B aligned!) */
    int32_t  sb_q5[DCA_MAX_CH][DCA_MAX_SAMP][DCA_MAX_SUBBAND] __attribute__((aligned(64)));
    float    ch_pcm[DCA_MAX_CH][1024]                         __attribute__((aligned(64)));
    uint8_t  swap_tmp[16384]                                  __attribute__((aligned(64)));
};

static struct dca_core_state g_dca __attribute__((aligned(64)));

#ifdef DCA_HOST_TEST
static void host_qmf32_synth(const int32_t *subband_q5_in, uint32_t nsamp,
                             float *hist_x, float *hist_z, uint32_t *head_ptr,
                             const float *fir512, float *pcm_out) {
    uint32_t head = (*head_ptr) & 15U;
    float raZ[64];
    for (int i = 0; i < 64; i++) raZ[i] = hist_z[i];

    for (uint32_t s = 0; s < nsamp; s++) {
        const int32_t *xi = subband_q5_in + s * 32U;
        float x[32];
        for (int i = 0; i < 32; i++) x[i] = (float)xi[i];
        float A[16], B[16];
        for (int k = 0; k < 16; k++) { A[k] = 0.0f; B[k] = 0.0f; }
        for (int i = 0; i < 16; i++) {
            float pA = x[2 * i] + x[2 * i + 1];
            float pB = x[2 * i] + (i > 0 ? x[2 * i - 1] : 0.0f);
            for (int k = 0; k < 16; k++) {
                A[k] += pA * dca_cos_mod_A[i][k];
                B[k] += pB * dca_cos_mod_B[i][k];
            }
        }
        float *slot = hist_x + head * 32U;
        for (int k = 0; k < 16; k++) {
            slot[k]      = dca_cos_mod_S[k] * (A[k] + B[k]);
            slot[31 - k] = dca_cos_mod_D[k] * (A[k] - B[k]);
        }
        for (uint32_t m = 0; m < 8U; m++) {
            const float *hx = hist_x + (((head + 2U * m) & 15U) * 32U);
            const float *fc = fir512 + m * 64U;
            for (int i = 0; i < 32; i++) {
                int k = 31 - i;
                raZ[i]      += fc[i]      * ( hx[i] - hx[k]);
                raZ[32 + i] += fc[32 + i] * (-hx[i] - hx[k]);
            }
        }
        const float scale = 1.0f / 2097152.0f; /* 2^-21 */
        for (int i = 0; i < 32; i++) {
            pcm_out[s * 32U + (uint32_t)i] = raZ[i] * scale;
            raZ[i]      = raZ[32 + i];
            raZ[32 + i] = 0.0f;
        }
        head = (head - 1U) & 15U;
    }
    for (int i = 0; i < 64; i++) hist_z[i] = raZ[i];
    *head_ptr = head;
}

static void host_downmix_51(const float *c, const float *l, const float *r,
                            const float *sl, const float *sr,
                            float *out_l, float *out_r, uint32_t n) {
    const float cs   = 0.70710678f;
    const float norm = 0.58578644f;
    for (uint32_t i = 0; i < n; i++) {
        out_l[i] = (l[i] + cs * c[i] + cs * sl[i]) * norm;
        out_r[i] = (r[i] + cs * c[i] + cs * sr[i]) * norm;
    }
}
#define DCA_QMF_SYNTH host_qmf32_synth
#define DCA_DMIX_51   host_downmix_51
#else
#define DCA_QMF_SYNTH mvex_dca_qmf32_synth
#define DCA_DMIX_51   mvex_dca_downmix_51_to_stereo
#endif

int mvex_dts_init(void) {
    knc_memzero(&g_dca, sizeof(g_dca));
    return 0;
}

void mvex_dts_reset(void) {
    knc_memzero(&g_dca, sizeof(g_dca));
}

int mvex_dts_decode_packet(const uint8_t *pkt, uint32_t len,
                           float *out_l, float *out_r, uint32_t *out_frames) {
    if (out_frames) *out_frames = 512U;
    if (!pkt || len < 16U) {
        knc_memzero(out_l, 512U * sizeof(float));
        knc_memzero(out_r, 512U * sizeof(float));
        return -1;
    }

    /* Locate 32-bit Core Syncword (16-bit BE 0x7FFE8001 or LE 0xFE7F0180) */
    const uint8_t *src = (const uint8_t *)0;
    uint32_t src_len = 0U;
    for (uint32_t i = 0; i + 16U <= len; i++) {
        if (pkt[i] == 0x7FU && pkt[i + 1] == 0xFEU && pkt[i + 2] == 0x80U && pkt[i + 3] == 0x01U) {
            src = pkt + i;
            src_len = len - i;
            break;
        }
        if (pkt[i] == 0xFEU && pkt[i + 1] == 0x7FU && pkt[i + 2] == 0x01U && pkt[i + 3] == 0x80U) {
            uint32_t n = (len - i) & ~1U;
            if (n > sizeof(g_dca.swap_tmp)) n = sizeof(g_dca.swap_tmp);
            for (uint32_t j = 0; j < n; j += 2U) {
                g_dca.swap_tmp[j]     = pkt[i + j + 1U];
                g_dca.swap_tmp[j + 1] = pkt[i + j];
            }
            src = g_dca.swap_tmp;
            src_len = n;
            break;
        }
    }
    if (!src) {
        knc_memzero(out_l, 512U * sizeof(float));
        knc_memzero(out_r, 512U * sizeof(float));
        return -2;
    }

    struct dca_bs b;
    b.buf     = src;
    b.bit_pos = 32U;
    b.bit_len = src_len * 8U;

    /* ==== §5.4.2 Core Frame Header ==== */
    (void)bs_get(&b, 1U);                 /* ftype */
    (void)bs_get(&b, 5U);                 /* deficit */
    uint32_t cpf      = bs_get(&b, 1U);
    uint32_t nblks    = bs_get(&b, 7U) + 1U;
    uint32_t fsize    = bs_get(&b, 14U) + 1U;
    uint32_t amode    = bs_get(&b, 6U);
    (void)bs_get(&b, 4U);                 /* sfreq */
    uint32_t rate     = bs_get(&b, 5U);
    (void)bs_get(&b, 1U);                 /* fixedbit */
    uint32_t dynf     = bs_get(&b, 1U);
    (void)bs_get(&b, 1U);                 /* timef */
    (void)bs_get(&b, 1U);                 /* auxf */
    (void)bs_get(&b, 1U);                 /* hdcd */
    (void)bs_get(&b, 3U);                 /* ext_id */
    (void)bs_get(&b, 1U);                 /* ext_flag */
    uint32_t aspf     = bs_get(&b, 1U);
    uint32_t lff      = bs_get(&b, 2U);
    uint32_t hflag    = bs_get(&b, 1U);
    if (cpf) (void)bs_get(&b, 16U);
    uint32_t filts    = bs_get(&b, 1U);
    (void)bs_get(&b, 4U);                 /* vernum */
    (void)bs_get(&b, 2U);                 /* chist */
    (void)bs_get(&b, 3U);                 /* pcmr */
    uint32_t sumf     = bs_get(&b, 1U);
    uint32_t sums     = bs_get(&b, 1U);
    (void)bs_get(&b, 4U);                 /* dialnorm */

    if (fsize < 16U || fsize > src_len) fsize = src_len;
    b.bit_len = fsize * 8U;

    uint32_t total_pcm = nblks * 32U;
    if (total_pcm > 1024U) total_pcm = 512U;
    if (out_frames) *out_frames = total_pcm;

    if (!hflag) {
        knc_memzero(g_dca.adpcm_hist, sizeof(g_dca.adpcm_hist));
    }

    /* ==== §5.4.3 Primary Audio Coding Header ==== */
    uint32_t nsubfs = bs_get(&b, 4U) + 1U;
    uint32_t npchs  = bs_get(&b, 3U) + 1U;
    if (npchs > DCA_MAX_CH) npchs = DCA_MAX_CH;

    uint32_t nsubs[DCA_MAX_CH];
    uint32_t nvqsub[DCA_MAX_CH];
    uint32_t joinx[DCA_MAX_CH];
    uint32_t thuff[DCA_MAX_CH];
    uint32_t shuff[DCA_MAX_CH];
    uint32_t bhuff[DCA_MAX_CH];
    uint8_t  sel[DCA_MAX_CH][26];
    uint8_t  adj_q4[DCA_MAX_CH][26];

    for (uint32_t c = 0; c < npchs; c++) {
        nsubs[c] = bs_get(&b, 5U) + 2U;
        if (nsubs[c] > DCA_MAX_SUBBAND) nsubs[c] = DCA_MAX_SUBBAND;
    }
    for (uint32_t c = 0; c < npchs; c++) {
        nvqsub[c] = bs_get(&b, 5U) + 1U;
        if (nvqsub[c] > nsubs[c]) nvqsub[c] = nsubs[c];
    }
    for (uint32_t c = 0; c < npchs; c++) joinx[c] = bs_get(&b, 3U);
    for (uint32_t c = 0; c < npchs; c++) thuff[c] = bs_get(&b, 2U);
    for (uint32_t c = 0; c < npchs; c++) shuff[c] = bs_get(&b, 3U);
    for (uint32_t c = 0; c < npchs; c++) bhuff[c] = bs_get(&b, 3U);

    for (uint32_t c = 0; c < npchs; c++) {
        for (uint32_t n = 0; n < 26U; n++) { sel[c][n] = 0U; adj_q4[c][n] = 16U; }
    }
    for (uint32_t c = 0; c < npchs; c++) sel[c][0] = (uint8_t)bs_get(&b, 1U);
    for (uint32_t n = 1; n < 5U; n++)
        for (uint32_t c = 0; c < npchs; c++) sel[c][n] = (uint8_t)bs_get(&b, 2U);
    for (uint32_t n = 5; n < 10U; n++)
        for (uint32_t c = 0; c < npchs; c++) sel[c][n] = (uint8_t)bs_get(&b, 3U);

    for (uint32_t c = 0; c < npchs; c++) {
        if (sel[c][0] == 0U) adj_q4[c][0] = g_adj_q4[bs_get(&b, 2U)];
    }
    for (uint32_t n = 1; n < 5U; n++) {
        for (uint32_t c = 0; c < npchs; c++) {
            if (sel[c][n] < 3U) adj_q4[c][n] = g_adj_q4[bs_get(&b, 2U)];
        }
    }
    for (uint32_t n = 5; n < 10U; n++) {
        for (uint32_t c = 0; c < npchs; c++) {
            if (sel[c][n] < 7U) adj_q4[c][n] = g_adj_q4[bs_get(&b, 2U)];
        }
    }
    if (cpf) (void)bs_get(&b, 16U);

    const uint32_t *step_tbl = (rate == 0x1FU) ? dca_step_lossless : dca_step_lossy;
    const float    *fir_tbl  = filts ? dca_fir_perfect : dca_fir_nonperfect;

    uint32_t pcm_off = 0U;

    /* ==== §5.5 & §5.6 Unpack Subframes ==== */
    for (uint32_t sf = 0; sf < nsubfs; sf++) {
        uint32_t nssc = bs_get(&b, 2U) + 1U;
        uint32_t psc  = bs_get(&b, 3U);
        uint32_t sb_samples = nssc * 8U + psc;
        if (sb_samples > DCA_MAX_SAMP) sb_samples = DCA_MAX_SAMP;

        uint8_t  pmode[DCA_MAX_CH][DCA_MAX_SUBBAND];
        uint16_t pvq[DCA_MAX_CH][DCA_MAX_SUBBAND];
        uint8_t  abits[DCA_MAX_CH][DCA_MAX_SUBBAND];
        uint8_t  tmode[DCA_MAX_CH][DCA_MAX_SUBBAND];
        uint32_t scales[DCA_MAX_CH][DCA_MAX_SUBBAND][2];
        uint32_t jscales_q16[DCA_MAX_CH][DCA_MAX_SUBBAND];

        knc_memzero(pmode, sizeof(pmode));
        knc_memzero(pvq, sizeof(pvq));
        knc_memzero(abits, sizeof(abits));
        knc_memzero(tmode, sizeof(tmode));
        knc_memzero(scales, sizeof(scales));

        for (uint32_t c = 0; c < npchs; c++)
            for (uint32_t n = 0; n < nsubs[c]; n++)
                pmode[c][n] = (uint8_t)bs_get(&b, 1U);

        for (uint32_t c = 0; c < npchs; c++)
            for (uint32_t n = 0; n < nsubs[c]; n++)
                if (pmode[c][n]) pvq[c][n] = (uint16_t)bs_get(&b, 12U);

        for (uint32_t c = 0; c < npchs; c++) {
            uint32_t bh = bhuff[c];
            for (uint32_t n = 0; n < nvqsub[c]; n++) {
                int32_t ab = 0;
                if (bh < 5U)       ab = bs_get_huff(&b, dca_bhuff_book[bh]);
                else if (bh == 5U) ab = (int32_t)bs_get(&b, 4U);
                else if (bh == 6U) ab = (int32_t)bs_get(&b, 5U);
                if (ab < 0) ab = 0;
                if (ab > 26) ab = 26;
                abits[c][n] = (uint8_t)ab;
            }
        }

        if (nssc > 1U) {
            for (uint32_t c = 0; c < npchs; c++) {
                int bk = dca_tmode_book[thuff[c] & 3U];
                for (uint32_t n = 0; n < nvqsub[c]; n++) {
                    if (abits[c][n] > 0U) {
                        int32_t tm = bs_get_huff(&b, bk);
                        if (tm < 0) tm = 0;
                        tmode[c][n] = (uint8_t)tm;
                    }
                }
            }
        }

        for (uint32_t c = 0; c < npchs; c++) {
            uint32_t sh = shuff[c];
            const uint32_t *stbl = (sh == 6U) ? dca_scale7 : dca_scale6;
            uint32_t smask = (sh == 6U) ? 127U : 63U;
            int32_t sc_sum = 0;

            for (uint32_t n = 0; n < nvqsub[c]; n++) {
                if (abits[c][n] > 0U) {
                    int32_t sc;
                    if (sh < 5U) { sc_sum += bs_get_huff(&b, dca_shuff_book[sh]); sc = sc_sum; }
                    else if (sh == 5U) sc = (int32_t)bs_get(&b, 6U);
                    else               sc = (int32_t)bs_get(&b, 7U);
                    scales[c][n][0] = stbl[(uint32_t)sc & smask];

                    if (tmode[c][n] > 0U) {
                        if (sh < 5U) { sc_sum += bs_get_huff(&b, dca_shuff_book[sh]); sc = sc_sum; }
                        else if (sh == 5U) sc = (int32_t)bs_get(&b, 6U);
                        else               sc = (int32_t)bs_get(&b, 7U);
                        scales[c][n][1] = stbl[(uint32_t)sc & smask];
                    }
                }
            }
            for (uint32_t n = nvqsub[c]; n < nsubs[c]; n++) {
                int32_t sc;
                if (sh < 5U) { sc_sum += bs_get_huff(&b, dca_shuff_book[sh]); sc = sc_sum; }
                else if (sh == 5U) sc = (int32_t)bs_get(&b, 6U);
                else               sc = (int32_t)bs_get(&b, 7U);
                scales[c][n][0] = stbl[(uint32_t)sc & smask];
            }
        }

        uint32_t join_shuff[DCA_MAX_CH];
        for (uint32_t c = 0; c < npchs; c++) {
            join_shuff[c] = (joinx[c] > 0U) ? bs_get(&b, 3U) : 0U;
        }
        for (uint32_t c = 0; c < npchs; c++) {
            if (joinx[c] > 0U) {
                uint32_t src_ch = joinx[c] - 1U;
                if (src_ch < npchs) {
                    uint32_t jsh = join_shuff[c];
                    for (uint32_t n = nsubs[c]; n < nsubs[src_ch]; n++) {
                        int32_t js;
                        if (jsh < 5U)       js = bs_get_huff(&b, dca_shuff_book[jsh]);
                        else if (jsh == 5U) js = (int32_t)bs_get(&b, 6U);
                        else                js = (int32_t)bs_get(&b, 7U);
                        int32_t idx = js + 64;
                        if (idx < 0) idx = 0;
                        if (idx > 128) idx = 128;
                        jscales_q16[c][n] = dca_jscale_q16[idx];
                    }
                }
            }
        }

        if (dynf) (void)bs_get(&b, 8U);
        if (cpf)  (void)bs_get(&b, 16U);

        for (uint32_t c = 0; c < npchs; c++) {
            knc_memzero(g_dca.sb_q5[c], (size_t)sb_samples * DCA_MAX_SUBBAND * sizeof(int32_t));
        }

        /* ==== §5.6 HF-VQ Subbands (exact Q5: vec[m] is Q4 -> *2 = Q5!) ==== */
        for (uint32_t c = 0; c < npchs; c++) {
            for (uint32_t n = nvqsub[c]; n < nsubs[c]; n++) {
                uint32_t vqi = bs_get(&b, 10U) & 1023U;
                int64_t sc2 = (int64_t)scales[c][n][0] << 1;
                const int8_t *vec = dca_hf_vq[vqi];
                for (uint32_t m = 0; m < sb_samples; m++) {
                    g_dca.sb_q5[c][m][n] = (int32_t)((int64_t)vec[m] * sc2);
                }
            }
        }

        /* ==== §5.6 LFE Channel (consume exact bitstream fields) ==== */
        if (lff == 1U || lff == 2U) {
            uint32_t nlfe = 2U * lff * nssc;
            for (uint32_t i = 0; i < nlfe; i++) (void)bs_get(&b, 8U);
            (void)bs_get(&b, 8U);
        }

        /* ==== §5.6 Subsubframe Audio Data Arrays (pure exact 64-bit Q5 integer!) ==== */
        for (uint32_t ssf = 0; ssf < nssc; ssf++) {
            uint32_t sbase = ssf * 8U;
            for (uint32_t c = 0; c < npchs; c++) {
                for (uint32_t n = 0; n < nvqsub[c]; n++) {
                    uint32_t ab = abits[c][n];
                    int32_t  q[8] = {0,0,0,0,0,0,0,0};

                    if (ab == 0U) {
                        /* silent */
                    } else if (ab <= 10U) {
                        uint32_t sl = sel[c][ab - 1U];
                        if (sl < g_max_sel[ab - 1U]) {
                            int bk = dca_audio_book[ab - 1U][sl];
                            for (uint32_t m = 0; m < 8U; m++) q[m] = bs_get_huff(&b, bk);
                        } else if (ab <= 7U) {
                            uint32_t nbits = g_blk_bits[ab - 1U];
                            uint32_t lv    = g_blk_levels[ab - 1U];
                            int32_t  off   = (int32_t)((lv - 1U) >> 1);
                            for (uint32_t blk = 0; blk < 2U; blk++) {
                                uint32_t code = bs_get(&b, nbits);
                                for (uint32_t m = 0; m < 4U; m++) {
                                    q[blk * 4U + m] = (int32_t)(code % lv) - off;
                                    code /= lv;
                                }
                            }
                        } else {
                            uint32_t nbits = ab - 3U;
                            for (uint32_t m = 0; m < 8U; m++) q[m] = bs_get_signed(&b, nbits);
                        }
                    } else {
                        uint32_t nbits = ab - 3U;
                        for (uint32_t m = 0; m < 8U; m++) q[m] = bs_get_signed(&b, nbits);
                    }

                    /* Exact Q5 fixed-point dequant: (q * step_q22 * scale * adj_q4) >> 21 */
                    uint32_t tm   = tmode[c][n];
                    uint32_t sc_u = (tm == 0U || ssf < tm) ? scales[c][n][0] : scales[c][n][1];
                    uint32_t aj4  = (ab >= 1U && ab <= 10U) ? (uint32_t)adj_q4[c][ab - 1U] : 16U;
                    int64_t  mul  = (int64_t)step_tbl[ab] * (int64_t)sc_u * (int64_t)aj4;

                    for (uint32_t m = 0; m < 8U; m++) {
                        int64_t prod = mul * (int64_t)q[m];
                        int64_t rnd  = (prod >= 0) ? (1LL << 20) : -(1LL << 20);
                        g_dca.sb_q5[c][sbase + m][n] = (int32_t)((prod + rnd) >> 21);
                    }

                    /* Inverse 4-tap ADPCM in exact Q5 + Q13 integer arithmetic (ETSI C.3.3) */
                    if (pmode[c][n]) {
                        const int16_t *cv = dca_adpcm_vq[pvq[c][n] & 4095U];
                        int64_t c0 = cv[0], c1 = cv[1], c2 = cv[2], c3 = cv[3];
                        int32_t h0 = g_dca.adpcm_hist[c][n][0];
                        int32_t h1 = g_dca.adpcm_hist[c][n][1];
                        int32_t h2 = g_dca.adpcm_hist[c][n][2];
                        int32_t h3 = g_dca.adpcm_hist[c][n][3];
                        for (uint32_t m = 0; m < 8U; m++) {
                            int64_t pred = c0 * (int64_t)h0 + c1 * (int64_t)h1 +
                                           c2 * (int64_t)h2 + c3 * (int64_t)h3;
                            int32_t y = g_dca.sb_q5[c][sbase + m][n] + (int32_t)((pred + 4096LL) >> 13);
                            g_dca.sb_q5[c][sbase + m][n] = y;
                            h3 = h2; h2 = h1; h1 = h0; h0 = y;
                        }
                        g_dca.adpcm_hist[c][n][0] = h0;
                        g_dca.adpcm_hist[c][n][1] = h1;
                        g_dca.adpcm_hist[c][n][2] = h2;
                        g_dca.adpcm_hist[c][n][3] = h3;
                    } else {
                        g_dca.adpcm_hist[c][n][0] = g_dca.sb_q5[c][sbase + 7U][n];
                        g_dca.adpcm_hist[c][n][1] = g_dca.sb_q5[c][sbase + 6U][n];
                        g_dca.adpcm_hist[c][n][2] = g_dca.sb_q5[c][sbase + 5U][n];
                        g_dca.adpcm_hist[c][n][3] = g_dca.sb_q5[c][sbase + 4U][n];
                    }
                }
            }

            if (aspf || (ssf + 1U == nssc)) {
                (void)bs_get(&b, 16U);
            }
        }

        /* ==== Annex C.3.4 Joint Subband Coding (exact Q16 integer) ==== */
        for (uint32_t c = 0; c < npchs; c++) {
            if (joinx[c] > 0U) {
                uint32_t src_ch = joinx[c] - 1U;
                if (src_ch < npchs) {
                    for (uint32_t n = nsubs[c]; n < nsubs[src_ch]; n++) {
                        int64_t js = (int64_t)jscales_q16[c][n];
                        for (uint32_t m = 0; m < sb_samples; m++) {
                            g_dca.sb_q5[c][m][n] = (int32_t)(((int64_t)g_dca.sb_q5[src_ch][m][n] * js + 32768LL) >> 16);
                        }
                    }
                }
            }
        }

        /* ==== Annex C.3.5 Sum/Difference Decoding (exact integer) ==== */
        if (sumf && npchs >= 2U) {
            uint32_t cl = (amode == 9U || amode == 5U || amode == 7U) ? 1U : 0U;
            uint32_t cr = cl + 1U;
            if (cr < npchs) {
                for (uint32_t m = 0; m < sb_samples; m++) {
                    for (uint32_t n = 0; n < DCA_MAX_SUBBAND; n++) {
                        int32_t fl = g_dca.sb_q5[cl][m][n];
                        int32_t fr = g_dca.sb_q5[cr][m][n];
                        g_dca.sb_q5[cl][m][n] = fl + fr;
                        g_dca.sb_q5[cr][m][n] = fl - fr;
                    }
                }
            }
        }
        if (sums && npchs >= 5U) {
            for (uint32_t m = 0; m < sb_samples; m++) {
                for (uint32_t n = 0; n < DCA_MAX_SUBBAND; n++) {
                    int32_t sl = g_dca.sb_q5[3][m][n];
                    int32_t sr = g_dca.sb_q5[4][m][n];
                    g_dca.sb_q5[3][m][n] = sl + sr;
                    g_dca.sb_q5[4][m][n] = sl - sr;
                }
            }
        }

        /* ==== Annex C.3.6 512-bit KNC MVEX 32-Subband QMF Synthesis ==== */
        uint32_t sf_pcm = sb_samples * 32U;
        if (pcm_off + sf_pcm <= 1024U) {
            for (uint32_t c = 0; c < npchs; c++) {
                DCA_QMF_SYNTH(&g_dca.sb_q5[c][0][0], sb_samples,
                              g_dca.qmf_hist_x[c], g_dca.qmf_hist_z[c], &g_dca.qmf_head[c],
                              fir_tbl, g_dca.ch_pcm[c] + pcm_off);
            }
            pcm_off += sf_pcm;
        }
    }

    if (pcm_off == 0U) pcm_off = total_pcm;
    if (out_frames) *out_frames = pcm_off;

    /* ==== 5.1 / Stereo / Mono Downmix to Stereo L/R (100% 512-bit MVEX!) ==== */
    if (amode == 9U && npchs >= 5U) {
        DCA_DMIX_51(g_dca.ch_pcm[0], g_dca.ch_pcm[1], g_dca.ch_pcm[2],
                    g_dca.ch_pcm[3], g_dca.ch_pcm[4], out_l, out_r, pcm_off);
    } else if (npchs >= 2U) {
        uint32_t cl = (amode == 5U || amode == 7U) ? 1U : 0U;
        uint32_t cr = cl + 1U;
        DCA_COPY_PCM(out_l, g_dca.ch_pcm[cl], (size_t)pcm_off * sizeof(float));
        DCA_COPY_PCM(out_r, g_dca.ch_pcm[cr], (size_t)pcm_off * sizeof(float));
    } else {
        DCA_COPY_PCM(out_l, g_dca.ch_pcm[0], (size_t)pcm_off * sizeof(float));
        DCA_COPY_PCM(out_r, g_dca.ch_pcm[0], (size_t)pcm_off * sizeof(float));
    }
    return 0;
}
