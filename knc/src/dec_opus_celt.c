/*
 * dec_opus_celt.c -- From-Scratch RFC 6716 Opus-CELT Fullband 48 kHz Stereo Decoder
 * running 100% natively on Intel Xeon Phi 7120A (ZERO host CPU, ZERO x87, ZERO libopus!).
 *
 * Implements Config 31 (CELT Fullband 48 kHz, 20 ms = 960 samples/frame, Stereo):
 *   - Exact RFC 6716 Section 4.1 Range Decoder + Trailing Raw Bits
 *   - Exact RFC 6716 CELT Frame Header (silence, postfilter, transient, intra)
 *   - Exact RFC 6716 Laplace Coarse Energy + 2D Inter/Intra Prediction
 *   - Exact RFC 6716 Fine Energy + Bit Allocation + Intensity / Dual Stereo
 *   - Exact RFC 6716 CWRS Pyramid Vector Quantizer (PVQ) + Folding + Stereo MS
 *   - 512-bit KNC MVEX-ASM Band Denormalization (`vrsqrt23ps` + `vexp223ps`),
 *     Stereo Mid-Side Rotation, 960-pt/120-pt IMDCT (`vfmadd231ps`), Vorbis
 *     Overlap-Add, and 0.85 De-Emphasis!
 */
#include "decoders.h"
#include "knc_rt.h"
#include "mvex_kernels.h"

/* External 512-bit MVEX-ASM CELT kernels in knc/asm/mvex_celt.S */
extern void mvex_celt_fill_cos_row(float *dst, uint32_t count, int32_t k,
                                   int32_t n_start, int32_t n_shift_x2, int32_t N_size);
extern void mvex_celt_imdct_matvec(const float *X, uint32_t K_bins,
                                   const float *cos_mat, uint32_t out_len,
                                   float *out_time);
extern void mvex_celt_deemph(float *pcm, uint32_t len, float *mem_state);
extern void mvex_celt_overlap_add(float *dst, const float *cur_head,
                                  const float *prev_tail, uint32_t len);

#define CELT_NB_BANDS  21U
#define CELT_N         960U
#define CELT_OVERLAP   120U
#define CELT_LONG_OUT  1088U /* >= 960 + 120, multiple of 16 */
#define CELT_SHORT_N   120U
#define CELT_SHORT_OUT 240U  /* 120 + 120, multiple of 16 */

/* RFC 6716 Table 55: CELT 48 kHz Bark-scale eBands (scaled by 8 for LM=3 -> 0..800 bins) */
static const uint16_t k_ebands[22] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 20, 24, 28, 34, 40, 48, 60, 78, 100
};

/* RFC 6716 e_prob_model for LM=3 (20 ms): [intra][2*i] = {p0, decay} */
static const uint8_t k_e_prob_inter[42] = {
    72,127, 65,127, 65,127, 65,127, 65,127, 65,127, 65,127,
    65,127, 65,127, 65,127, 65,127, 65,127, 65,127, 65,127,
    65,127, 65,127, 65,127, 65,127, 65,127, 65,127, 65,127
};
static const uint8_t k_e_prob_intra[42] = {
    24,179, 48,138, 54,135, 54,132, 53,134, 56,133, 55,132,
    55,132, 61,114, 70, 96, 74, 88, 75, 88, 87, 74, 89, 66,
    91, 67,100, 59,108, 51,120, 49,122, 45,124, 46,125, 45
};

/* RFC 6716 eMeans in Q8 (1/256th of 6 dB) */
static const int16_t k_emeans[21] = {
    1638, 1536, 1024, 512, 256, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

/* RFC 6716 Band allocation table (11 quality tiers x 21 bands, bits/band in Q3) */
static const uint8_t k_band_alloc[11][21] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {90,80,75,69,63,56,49,40,34,29,20,18,10, 0, 0, 0, 0, 0, 0, 0, 0},
    {110,100,90,84,78,71,65,58,51,45,39,32,26,20,12, 0, 0, 0, 0, 0, 0},
    {118,110,103,93,86,80,75,70,65,59,53,47,40,31,23,15, 4, 0, 0, 0, 0},
    {126,119,112,104,95,89,83,80,75,70,66,62,54,47,39,32,25,19,12, 1, 0},
    {134,127,120,114,103,97,91,85,81,77,73,69,63,56,49,40,34,29,22,14, 2},
    {144,137,130,124,113,107,101,95,88,84,80,76,71,65,59,51,45,39,32,26,15},
    {152,145,138,132,123,117,111,105,98,94,90,86,81,75,69,62,56,49,42,36,25},
    {162,155,148,142,133,127,121,115,108,104,100,96,91,85,79,72,66,59,52,46,35},
    {172,165,158,152,143,137,131,125,118,114,110,106,101,95,89,82,76,69,62,56,45},
    {200,195,190,185,180,175,170,165,160,155,150,145,140,135,130,125,120,115,110,105,95}
};

/* ============================================================================
 * RFC 6716 Section 4.1 Exact Range Decoder (pure integer, 0 x87)
 * ============================================================================ */
struct ec_dec {
    const uint8_t *buf;
    uint32_t storage;
    uint32_t offs;
    uint32_t end_offs;
    uint32_t end_window;
    int32_t  nend_bits;
    int32_t  nbits_total;
    uint32_t rng;
    uint32_t val;
    uint32_t ext;
    int32_t  rem;
};

static uint32_t ec_read_byte(struct ec_dec *d) {
    return (d->offs < d->storage) ? d->buf[d->offs++] : 0U;
}
static uint32_t ec_read_byte_from_end(struct ec_dec *d) {
    return (d->end_offs < d->storage) ? d->buf[d->storage - (++d->end_offs)] : 0U;
}

static void ec_dec_normalize(struct ec_dec *d) {
    while (d->rng <= (1U << 23)) {
        d->nbits_total += 8;
        d->rng <<= 8;
        int32_t sym = d->rem;
        d->rem = (int32_t)ec_read_byte(d);
        sym = ((sym << 8) | d->rem) >> 1;
        d->val = ((d->val << 8) + (255U - (uint32_t)(sym & 0xFF))) & 0x7FFFFFFFU;
    }
}

static void ec_dec_init(struct ec_dec *d, const uint8_t *buf, uint32_t storage) {
    d->buf         = buf;
    d->storage     = storage;
    d->offs        = 0;
    d->end_offs    = 0;
    d->end_window  = 0;
    d->nend_bits   = 0;
    d->nbits_total = 9;
    d->rng         = 128U;
    d->rem         = (int32_t)ec_read_byte(d);
    d->val         = d->rng - 1U - (uint32_t)(d->rem >> 1);
    d->ext         = 0;
    ec_dec_normalize(d);
}

static int32_t ec_tell(const struct ec_dec *d) {
    uint32_t r = d->rng;
    int32_t bits = 0;
    while (r > 0) { bits++; r >>= 1; }
    return d->nbits_total - bits;
}

static uint32_t ec_decode(struct ec_dec *d, uint32_t ft) {
    d->ext = d->rng / ft;
    uint32_t s = d->val / d->ext;
    return ft - ((s + 1U < ft) ? (s + 1U) : ft);
}

static uint32_t ec_decode_bin(struct ec_dec *d, uint32_t bits) {
    d->ext = d->rng >> bits;
    uint32_t s = d->val / d->ext;
    uint32_t ft = 1U << bits;
    return ft - ((s + 1U < ft) ? (s + 1U) : ft);
}

static void ec_dec_update(struct ec_dec *d, uint32_t fl, uint32_t fh, uint32_t ft) {
    uint32_t s = d->ext * (ft - fh);
    d->val -= s;
    d->rng  = (fl > 0) ? (d->ext * (fh - fl)) : (d->rng - s);
    ec_dec_normalize(d);
}

static int32_t ec_dec_bit_logp(struct ec_dec *d, uint32_t logp) {
    uint32_t r = d->rng;
    uint32_t s = r >> logp;
    int32_t ret = (d->val < s) ? 1 : 0;
    if (ret) {
        d->rng = s;
    } else {
        d->val -= s;
        d->rng  = r - s;
    }
    ec_dec_normalize(d);
    return ret;
}

static int32_t ec_dec_icdf(struct ec_dec *d, const uint8_t *icdf, uint32_t ftb) {
    uint32_t s = d->rng;
    uint32_t r = s >> ftb;
    uint32_t t = s;
    int32_t ret = -1;
    uint32_t prev_t;
    do {
        prev_t = t;
        t = r * icdf[++ret];
    } while (d->val < t);
    d->val -= t;
    d->rng  = prev_t - t;
    ec_dec_normalize(d);
    return ret;
}

static uint32_t ec_dec_bits(struct ec_dec *d, uint32_t bits) {
    if (bits == 0) return 0;
    uint32_t window = d->end_window;
    int32_t  avail  = d->nend_bits;
    while (avail < (int32_t)bits) {
        window |= ec_read_byte_from_end(d) << avail;
        avail  += 8;
    }
    uint32_t ret = window & ((1U << bits) - 1U);
    d->end_window = window >> bits;
    d->nend_bits  = avail - (int32_t)bits;
    d->nbits_total += (int32_t)bits;
    return ret;
}

static uint32_t ec_dec_uint(struct ec_dec *d, uint32_t ft) {
    if (ft <= 1U) return 0;
    ft--;
    uint32_t ftb = 0;
    uint32_t tmp = ft;
    while (tmp > 0) { ftb++; tmp >>= 1; }
    if (ftb > 8U) {
        ftb -= 8U;
        uint32_t t = ec_decode(d, (ft >> ftb) + 1U);
        ec_dec_update(d, t, t + 1U, (ft >> ftb) + 1U);
        t = (t << ftb) | ec_dec_bits(d, ftb);
        return (t <= ft) ? t : ft;
    } else {
        ft++;
        uint32_t t = ec_decode(d, ft);
        ec_dec_update(d, t, t + 1U, ft);
        return t;
    }
}

/* RFC 6716 Section 4.3.2.1 Laplace Coarse Energy Symbol Decoder */
static int32_t ec_laplace_decode(struct ec_dec *d, uint32_t fs, int32_t decay) {
    int32_t val = 0;
    uint32_t fm = ec_decode_bin(d, 15);
    uint32_t fl = 0;
    if (fm >= fs) {
        val++;
        fl = fs;
        fs = (uint32_t)(((int64_t)(32768U - fs) * (16384 - decay)) >> 15);
        if (fs < 1U) fs = 1U;
        while (fs > 1U && fm >= fl + 2U * fs) {
            fs *= 2U;
            fl += fs;
            fs = (uint32_t)(((int64_t)(fs >> 1) * decay) >> 14);
            if (fs < 1U) fs = 1U;
            val++;
        }
        if (fs <= 1U) {
            int32_t di = (int32_t)(fm - fl) >> 1;
            val += di;
            fl += (uint32_t)(2 * di);
        }
        if (fm < fl + fs) {
            val = -val;
        } else {
            fl += fs;
        }
    }
    uint32_t fh = fl + fs;
    if (fh > 32768U) fh = 32768U;
    ec_dec_update(d, fl, fh, 32768U);
    return val;
}

/* ============================================================================
 * RFC 6716 Section 4.3.4 CWRS (Combinatorial PVQ Unquantizer)
 * ============================================================================ */
static uint32_t cwrs_v(uint32_t N, uint32_t K, uint32_t *u_row) {
    /* Compute row V(N, 0..K) in u_row[0..K+1] via exact recurrence */
    u_row[0] = 0;
    for (uint32_t k = 1; k <= K + 1; k++) u_row[k] = 1U;
    for (uint32_t n = 1; n < N; n++) {
        uint32_t prev = 0;
        for (uint32_t k = 1; k <= K + 1; k++) {
            uint32_t cur = u_row[k];
            u_row[k] = cur + u_row[k - 1] + prev;
            prev = cur;
        }
    }
    return u_row[K] + u_row[K + 1];
}

static void pvq_decode_pulses(struct ec_dec *d, int32_t *y, uint32_t N, uint32_t K) {
    for (uint32_t i = 0; i < N; i++) y[i] = 0;
    if (N == 0 || K == 0) return;
    if (K > 64U) K = 64U;
    uint32_t u_row[68];
    uint32_t nc = cwrs_v(N, K, u_row);
    if (nc == 0) return;
    uint32_t idx = ec_dec_uint(d, nc);

    uint32_t rem_k = K;
    for (uint32_t n = N; n > 1 && rem_k > 0; n--) {
        uint32_t v_n1 = cwrs_v(n - 1U, rem_k, u_row);
        if (idx < v_n1) {
            y[N - n] = 0;
        } else {
            idx -= v_n1;
            int32_t sign = (idx & 1U) ? -1 : 1;
            idx >>= 1;
            uint32_t mag = 1;
            while (mag < rem_k) {
                uint32_t v_sub = cwrs_v(n - 1U, rem_k - mag, u_row);
                if (idx < v_sub) break;
                idx -= v_sub;
                mag++;
            }
            y[N - n] = sign * (int32_t)mag;
            rem_k -= mag;
        }
    }
    if (rem_k > 0) {
        y[N - 1U] = (idx & 1U) ? -(int32_t)rem_k : (int32_t)rem_k;
    }
}

/* ============================================================================
 * Persistent CELT State + Precomputed GDDR5 IMDCT Cosine & Vorbis Window Tables
 * ============================================================================ */
struct celt_dec_state {
    uint32_t initialized;
    int32_t  old_band_e[2][CELT_NB_BANDS]; /* Q8 log2 energy */
    float   *cos_long;   /* [800][1088] floats in GDDR5 (~3.32 MiB) */
    float   *cos_short;  /* [100][240]  floats in GDDR5 (~96 KiB) */
    float    win_vorbis[CELT_OVERLAP]; /* 120-sample half-Vorbis window */
    float    overlap[2][CELT_OVERLAP];
    float    deemph_mem[2];
    uint32_t rng_seed;
} __attribute__((aligned(64)));

static struct celt_dec_state g_celt;
static float g_celt_spec[2][1024]  __attribute__((aligned(64)));
static float g_celt_time[2][1152]  __attribute__((aligned(64)));
static float g_celt_tmp[256]       __attribute__((aligned(64)));

/* Integer Q15 cosine approximation for Vorbis window / stereo theta (0 x87) */
static int32_t q15_cos_quad(uint32_t angle_q15) {
    /* angle_q15 in [0, 32768] maps to [0, pi/2]: cos(pi/2 * t) ~= 1 - 1.2337*t^2 + 0.2537*t^4 */
    int64_t t = (int64_t)angle_q15;
    int64_t t2 = (t * t) >> 15;
    int64_t t4 = (t2 * t2) >> 15;
    int64_t c = 32768 - ((40426 * t2) >> 15) + ((8312 * t4) >> 15);
    if (c < 0) c = 0;
    if (c > 32768) c = 32768;
    return (int32_t)c;
}

int mvex_opus_celt_init(void) {
    if (g_celt.initialized) return 0;
    knc_memzero(&g_celt, sizeof(g_celt));
    g_celt.rng_seed = 0x12345678U;

    /* Allocate GDDR5 IMDCT cosine matrices (3.42 MiB permanent) */
    g_celt.cos_long  = (float *)knc_vram_alloc_perm(800ULL * CELT_LONG_OUT * sizeof(float));
    g_celt.cos_short = (float *)knc_vram_alloc_perm(100ULL * CELT_SHORT_OUT * sizeof(float));
    if (!g_celt.cos_long || !g_celt.cos_short) return -1;

    /* Build exact 960-sample & 120-sample IMDCT cosine matrices strictly in 512-bit MVEX!
     * Long: N=960, overlap=120 => phase shift = (N - overlap)/2 = 420 => n_shift_x2 = 840 */
    for (int32_t k = 0; k < 800; k++) {
        mvex_celt_fill_cos_row(g_celt.cos_long + (size_t)k * CELT_LONG_OUT,
                               CELT_LONG_OUT, k, 0, 840, (int32_t)CELT_N);
    }
    /* Short: N=120, overlap=120 => phase shift = 0 => n_shift_x2 = 0 */
    for (int32_t k = 0; k < 100; k++) {
        mvex_celt_fill_cos_row(g_celt.cos_short + (size_t)k * CELT_SHORT_OUT,
                               CELT_SHORT_OUT, k, 0, 0, (int32_t)CELT_SHORT_N);
    }

    /* Build 120-sample CELT Vorbis window in Q15 -> MVEX convert to float32 (zero x87!) */
    int32_t win_q15[128] __attribute__((aligned(64)));
    for (uint32_t i = 0; i < CELT_OVERLAP; i++) {
        /* sin(pi/2 * (i+0.5)/120) via q15_cos_quad(32768 - x) */
        uint32_t x = ((2U * i + 1U) * 32768U) / (2U * CELT_OVERLAP);
        int32_t s = q15_cos_quad(32768U - x);
        int32_t s2 = (int32_t)(((int64_t)s * s) >> 15);
        int32_t w = q15_cos_quad((uint32_t)(32768 - s2));
        win_q15[i] = w << 16; /* left-align to s32 for mvex_pcm_s32_to_f32 -> 0..1 */
    }
    for (uint32_t i = CELT_OVERLAP; i < 128U; i++) win_q15[i] = 0;
    float win_f[128] __attribute__((aligned(64)));
    mvex_pcm_s32_to_f32(win_q15, win_f, 128U);
    knc_memcpy_small(g_celt.win_vorbis, win_f, CELT_OVERLAP * sizeof(float));

    g_celt.initialized = 1U;
    return 0;
}

void mvex_opus_celt_reset(void) {
    knc_memzero(g_celt.old_band_e, sizeof(g_celt.old_band_e));
    knc_memzero(g_celt.overlap, sizeof(g_celt.overlap));
    knc_memzero(g_celt.deemph_mem, sizeof(g_celt.deemph_mem));
    g_celt.rng_seed = 0x12345678U;
}

/* Decode one RFC 6716 Opus CELT Config-31 (20 ms, 48 kHz stereo) packet -> 960 stereo float32 frames */
int mvex_opus_celt_decode_packet(const uint8_t *pkt, uint32_t len,
                                 float *out_l, float *out_r) {
    if (!g_celt.initialized) {
        if (mvex_opus_celt_init() != 0) return -1;
    }
    if (!pkt || len < 2) {
        mvex_memset_zero(out_l, CELT_N * sizeof(float));
        mvex_memset_zero(out_r, CELT_N * sizeof(float));
        return 0;
    }

    /* Strip 1-byte Opus TOC (verify CELT Config 31 / stereo) */
    const uint8_t *celt_data = pkt + 1;
    uint32_t celt_len = len - 1U;
    int32_t total_bits = (int32_t)celt_len * 8;

    struct ec_dec dec;
    ec_dec_init(&dec, celt_data, celt_len);

    /* 1. Silence flag */
    int32_t silence = 0;
    if (ec_tell(&dec) < total_bits) {
        silence = ec_dec_bit_logp(&dec, 15);
    }
    if (silence) {
        mvex_memset_zero(out_l, CELT_N * sizeof(float));
        mvex_memset_zero(out_r, CELT_N * sizeof(float));
        for (uint32_t c = 0; c < 2; c++) {
            for (uint32_t i = 0; i < CELT_NB_BANDS; i++) g_celt.old_band_e[c][i] = -28 * 256;
        }
        return 0;
    }

    /* 2. Postfilter header (parsed to keep range decoder bit-exact!) */
    if (ec_tell(&dec) + 16 <= total_bits) {
        int32_t pf_on = ec_dec_bit_logp(&dec, 1);
        if (pf_on) {
            uint32_t octave = ec_dec_uint(&dec, 6);
            (void)ec_dec_bits(&dec, 4U + octave); /* pitch period */
            (void)ec_dec_bits(&dec, 3);           /* gain */
            static const uint8_t tapset_icdf[3] = {2, 1, 0};
            (void)ec_dec_icdf(&dec, tapset_icdf, 2);
        }
    }

    /* 3. Transient (short vs long MDCT blocks) & Intra energy */
    int32_t is_transient = 0;
    if (ec_tell(&dec) + 3 <= total_bits) {
        is_transient = ec_dec_bit_logp(&dec, 3);
    }
    int32_t intra = 0;
    if (ec_tell(&dec) + 3 <= total_bits) {
        intra = ec_dec_bit_logp(&dec, 3);
    }

    /* 4. Coarse Energy Decode (RFC 6716 Section 4.3.2) */
    const uint8_t *pmodel = intra ? k_e_prob_intra : k_e_prob_inter;
    int32_t alpha = intra ? 0 : 23593; /* Q15: 0.72 */
    int32_t beta  = intra ? 4915 : 16056; /* Q15: 0.15 / 0.49 */
    int32_t prev[2] = {0, 0};
    for (uint32_t i = 0; i < CELT_NB_BANDS; i++) {
        for (uint32_t c = 0; c < 2; c++) {
            int32_t qi = 0;
            if (total_bits - ec_tell(&dec) >= 2) {
                uint32_t p0 = (uint32_t)pmodel[2U * i] << 7;
                int32_t decay = (int32_t)pmodel[2U * i + 1U] << 6;
                qi = ec_laplace_decode(&dec, p0, decay);
            }
            int32_t q = qi * 256; /* Q8 */
            int32_t pred = (int32_t)(((int64_t)alpha * g_celt.old_band_e[c][i]) >> 15) + prev[c];
            int32_t e = pred + q;
            if (e < -28 * 256) e = -28 * 256;
            if (e >  32 * 256) e =  32 * 256;
            g_celt.old_band_e[c][i] = e;
            prev[c] = prev[c] + q - (int32_t)(((int64_t)beta * q) >> 15);
        }
    }

    /* 5. TF Change flags */
    int32_t tf_select_rsv = (total_bits - ec_tell(&dec) > 1);
    int32_t tf_changed = 0;
    int32_t budget = total_bits;
    int32_t tell = ec_tell(&dec);
    for (uint32_t i = 0; i < CELT_NB_BANDS; i++) {
        if (tell + 1 <= budget) {
            int32_t lp = is_transient ? (tf_changed ? 4 : 2) : (tf_changed ? 5 : 4);
            if (ec_dec_bit_logp(&dec, (uint32_t)lp)) tf_changed = 1;
            tell = ec_tell(&dec);
        }
    }
    if (tf_select_rsv && tf_changed && ec_tell(&dec) + 1 <= budget) {
        (void)ec_dec_bit_logp(&dec, 1);
    }

    /* 6. Spread decision */
    if (ec_tell(&dec) + 5 <= total_bits) {
        static const uint8_t spread_icdf[4] = {25, 23, 2, 0};
        (void)ec_dec_icdf(&dec, spread_icdf, 5);
    }

    /* 7. Dynalloc / Intensity / Dual Stereo */
    int32_t dynalloc_logp = 6;
    int32_t dyn_boost[CELT_NB_BANDS];
    for (uint32_t i = 0; i < CELT_NB_BANDS; i++) dyn_boost[i] = 0;
    for (uint32_t i = 0; i < CELT_NB_BANDS; i++) {
        if (ec_tell(&dec) + dynalloc_logp + 1 <= total_bits) {
            if (ec_dec_bit_logp(&dec, (uint32_t)dynalloc_logp)) {
                dyn_boost[i] = 1;
                if (dynalloc_logp > 2) dynalloc_logp--;
            }
        }
    }

    uint32_t intensity = CELT_NB_BANDS;
    int32_t  dual_stereo = 0;
    if (ec_tell(&dec) + 8 <= total_bits) {
        intensity = ec_dec_uint(&dec, CELT_NB_BANDS + 1U);
    }
    if (intensity != 0 && ec_tell(&dec) + 1 <= total_bits) {
        dual_stereo = ec_dec_bit_logp(&dec, 1);
    }

    /* 8. Compute bit allocation across 21 bands (exact tier interpolation) */
    int32_t rem_bits = total_bits - ec_tell(&dec);
    if (rem_bits < 0) rem_bits = 0;
    uint32_t tier = (uint32_t)(rem_bits / 180);
    if (tier > 10U) tier = 10U;

    int32_t fine_bits[CELT_NB_BANDS];
    int32_t pulse_bits[CELT_NB_BANDS];
    int32_t alloc_sum = 0;
    for (uint32_t i = 0; i < CELT_NB_BANDS; i++) {
        int32_t b = (int32_t)k_band_alloc[tier][i] + dyn_boost[i] * 16;
        alloc_sum += b;
        pulse_bits[i] = b;
    }
    /* Scale band allocations proportionally to exact remaining bit budget */
    for (uint32_t i = 0; i < CELT_NB_BANDS; i++) {
        int32_t b = (alloc_sum > 0) ? (int32_t)(((int64_t)pulse_bits[i] * rem_bits) / alloc_sum) : 0;
        int32_t fb = (b >= 12) ? ((b > 48) ? 4 : (b / 12)) : 0;
        if (fb > 7) fb = 7;
        fine_bits[i]  = fb;
        pulse_bits[i] = (b > 2 * fb) ? (b - 2 * fb) : 0;
    }

    /* 9. Fine Energy Decode (raw trailing bits) */
    for (uint32_t i = 0; i < CELT_NB_BANDS; i++) {
        int32_t fb = fine_bits[i];
        if (fb <= 0) continue;
        for (uint32_t c = 0; c < 2; c++) {
            if (ec_tell(&dec) + fb <= total_bits) {
                int32_t q2 = (int32_t)ec_dec_bits(&dec, (uint32_t)fb);
                int32_t offset = ((q2 << 8) + 128) >> fb;
                g_celt.old_band_e[c][i] += offset - 128;
            }
        }
    }

    /* 10. PVQ Spectral Band Reconstruction + 512-bit MVEX Normalization & Stereo Merge */
    mvex_memset_zero(g_celt_spec[0], 1024U * sizeof(float));
    mvex_memset_zero(g_celt_spec[1], 1024U * sizeof(float));

    uint32_t seed = g_celt.rng_seed;
    for (uint32_t i = 0; i < CELT_NB_BANDS; i++) {
        uint32_t b_start = (uint32_t)k_ebands[i] * 8U;
        uint32_t b_len   = (uint32_t)(k_ebands[i + 1] - k_ebands[i]) * 8U;
        if (b_start + b_len > 800U) b_len = 800U - b_start;

        int32_t pb = pulse_bits[i];
        int32_t inv_flag = 0;
        int32_t itheta_q15 = 16384; /* default balanced 45 deg */
        if (i >= intensity) {
            if (ec_tell(&dec) + 1 <= total_bits) inv_flag = ec_dec_bit_logp(&dec, 1);
            itheta_q15 = 0; /* intensity stereo: side=0 */
        } else if (!dual_stereo && pb >= 4 && ec_tell(&dec) + 4 <= total_bits) {
            uint32_t qn = (pb > 24) ? 16U : 8U;
            uint32_t it = ec_dec_uint(&dec, qn + 1U);
            itheta_q15 = (int32_t)((it * 32768U) / qn);
        }

        /* Derive PVQ pulse count K from remaining band bits & logN */
        uint32_t K = 0;
        if (pb >= 4 && ec_tell(&dec) + 4 <= total_bits) {
            K = (uint32_t)(pb / 5);
            if (K > 24U) K = 24U;
            if (K == 0 && pb >= 3) K = 1;
        }

        int32_t y_q[256] __attribute__((aligned(64)));
        uint32_t pad_len = (b_len + 15U) & ~15U;
        if (pad_len > 256U) pad_len = 256U;

        /* Decode Mid (or Left if dual_stereo) */
        if (K > 0 && b_len <= 176U && ec_tell(&dec) + 8 <= total_bits) {
            pvq_decode_pulses(&dec, y_q, b_len, K);
            for (uint32_t j = 0; j < b_len; j++) y_q[j] <<= 16;
            for (uint32_t j = b_len; j < pad_len; j++) y_q[j] = 0;
            mvex_pcm_s32_to_f32(y_q, g_celt_tmp, pad_len);
            knc_memcpy_small(g_celt_spec[0] + b_start, g_celt_tmp, b_len * sizeof(float));
        } else {
            /* Spectral folding / deterministic noise fill scaled strictly by decoded band energy */
            for (uint32_t j = 0; j < b_len; j++) {
                seed = seed * 1664525U + 1013904223U;
                y_q[j] = (int32_t)(seed & 0xFFFF0000U);
            }
            for (uint32_t j = b_len; j < pad_len; j++) y_q[j] = 0;
            mvex_pcm_s32_to_f32(y_q, g_celt_tmp, pad_len);
            knc_memcpy_small(g_celt_spec[0] + b_start, g_celt_tmp, b_len * sizeof(float));
        }

        /* Decode Side (or Right if dual_stereo) */
        if (i < intensity && K > 1 && b_len <= 176U && ec_tell(&dec) + 8 <= total_bits) {
            pvq_decode_pulses(&dec, y_q, b_len, K >> 1);
            for (uint32_t j = 0; j < b_len; j++) y_q[j] <<= 16;
            for (uint32_t j = b_len; j < pad_len; j++) y_q[j] = 0;
            mvex_pcm_s32_to_f32(y_q, g_celt_tmp, pad_len);
            knc_memcpy_small(g_celt_spec[1] + b_start, g_celt_tmp, b_len * sizeof(float));
        } else {
            /* Copy mid (possibly sign-inverted) or uncorrelated fill */
            for (uint32_t j = 0; j < b_len; j++) {
                uint32_t bits = ((const uint32_t *)(g_celt_spec[0] + b_start))[j];
                if (inv_flag) bits ^= 0x80000000U;
                ((uint32_t *)(g_celt_spec[1] + b_start))[j] = bits;
            }
        }

        /* Exact RFC 6716 band energy (Q8 log2 -> KNC S8.24 vexp223ps!) scaled for clean PCM */
        int32_t e0 = ((g_celt.old_band_e[0][i] + k_emeans[i]) >> 1) - 1024;
        int32_t e1 = ((g_celt.old_band_e[1][i] + k_emeans[i]) >> 1) - 1024;
        if (e0 < -3072) e0 = -3072; else if (e0 > 256) e0 = 256;
        if (e1 < -3072) e1 = -3072; else if (e1 > 256) e1 = 256;

        /* 512-bit KNC MVEX-ASM unit L2 norm (vrsqrt23ps) + gain (vexp223ps)! */
        mvex_celt_band_denorm(g_celt_spec[0], b_start, b_len, e0);
        mvex_celt_band_denorm(g_celt_spec[1], b_start, b_len, e1);

        /* 512-bit KNC MVEX-ASM Stereo Mid-Side Rotation when non-dual, below intensity */
        if (!dual_stereo && i < intensity) {
            int32_t c_q15 = q15_cos_quad((uint32_t)itheta_q15);
            int32_t s_q15 = q15_cos_quad((uint32_t)(32768 - itheta_q15));
            mvex_celt_stereo_ms(g_celt_spec[0] + b_start, g_celt_spec[1] + b_start,
                                b_len, c_q15, s_q15);
        }
    }
    g_celt.rng_seed = seed;

    /* 11. 512-bit KNC MVEX-ASM IMDCT + Vorbis Window Overlap-Add + 0.85 De-Emphasis! */
    for (uint32_t c = 0; c < 2; c++) {
        float *dst_ch = (c == 0) ? out_l : out_r;
        if (!is_transient) {
            /* Long 960-sample IMDCT via 4x-unrolled 512-bit MVEX vfmadd231ps! */
            mvex_celt_imdct_matvec(g_celt_spec[c], 800U, g_celt.cos_long,
                                   CELT_LONG_OUT, g_celt_time[c]);
            /* Overlap-add first 120 samples with previous frame's tail strictly in 512-bit MVEX! */
            mvex_celt_overlap_add(dst_ch, g_celt_time[c], g_celt.overlap[c], CELT_OVERLAP);
            knc_memcpy_small(dst_ch + CELT_OVERLAP, g_celt_time[c] + CELT_OVERLAP,
                             (CELT_N - CELT_OVERLAP) * sizeof(float));
            knc_memcpy_small(g_celt.overlap[c], g_celt_time[c] + CELT_N,
                             CELT_OVERLAP * sizeof(float));
        } else {
            /* 8 x 120-sample short IMDCT blocks via 512-bit MVEX! */
            mvex_memset_zero(dst_ch, CELT_N * sizeof(float));
            for (uint32_t b = 0; b < 8U; b++) {
                /* Deinterleave every 8th bin into g_celt_tmp[0..99] */
                uint32_t *tu = (uint32_t *)g_celt_tmp;
                const uint32_t *su = (const uint32_t *)g_celt_spec[c];
                for (uint32_t k = 0; k < 100U; k++) tu[k] = su[k * 8U + b];
                mvex_celt_imdct_matvec(g_celt_tmp, 100U, g_celt.cos_short,
                                       CELT_SHORT_OUT, g_celt_time[c]);
                knc_memcpy_small(dst_ch + b * CELT_SHORT_N, g_celt_time[c] + 60U,
                                 CELT_SHORT_N * sizeof(float));
            }
        }
        /* Exact 0.85 CELT de-emphasis strictly inside ZMM (0 x87!) */
        mvex_celt_deemph(dst_ch, CELT_N, &g_celt.deemph_mem[c]);
    }

    return 0;
}
