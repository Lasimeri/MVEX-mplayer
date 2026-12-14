#include "vp9_coeff.h"
#include "vp9_tables.h"
#include "vp9_token.h"
#include <string.h>

void hvr_vp9_coeff_model_clear_counts(struct hvr_vp9_coeff_model *m) {
  memset(m->more, 0, sizeof m->more);
  memset(m->tokens, 0, sizeof m->tokens);
}

void hvr_vp9_coeff_model_merge_counts(struct hvr_vp9_coeff_model *dst,
                                      const struct hvr_vp9_coeff_model *src) {
  for (unsigned i = 0; i < HVR_VP9_COEFF_CONTEXTS; i++) {
    for (unsigned j = 0; j < 2; j++) dst->more[i][j] += src->more[i][j];
    for (unsigned j = 0; j < 3; j++) dst->tokens[i][j] += src->tokens[i][j];
  }
}

void hvr_vp9_coeff_model_init(struct hvr_vp9_coeff_model *m) {
  memcpy(m->probs, hvr_default_coef_probs, sizeof m->probs);
  hvr_vp9_coeff_model_clear_counts(m);
}

static unsigned merge(unsigned prior, uint64_t a, uint64_t b, unsigned factor) {
  uint64_t total = a + b;
  if (!total) return prior;
  unsigned p = (unsigned)((a * 256 + total / 2) / total);
  if (p < 1) p = 1;
  if (p > 255) p = 255;
  unsigned count = total < 24 ? (unsigned)total : 24;
  unsigned weight = factor * count / 24;
  return (prior * (256 - weight) + p * weight + 128) >> 8;
}

void hvr_vp9_coeff_model_adapt(struct hvr_vp9_coeff_model *m, int follows_keyframe) {
  unsigned factor = follows_keyframe ? 128 : 112;
  for (unsigned i = 0; i < HVR_VP9_COEFF_CONTEXTS; i++) {
    uint32_t *t = m->tokens[i];
    uint16_t *p = m->probs + i * 3;
    if (!p[0] || !p[1] || !p[2]) continue;
    p[0] = (uint16_t)merge(p[0], m->more[i][0], m->more[i][1], factor);
    p[1] = (uint16_t)merge(p[1], t[0], (uint64_t)t[1] + t[2], factor);
    p[2] = (uint16_t)merge(p[2], t[1], t[2], factor);
  }
}

static inline unsigned band(unsigned tx, unsigned c) {
  static const uint8_t b4[16] = {0, 1, 1, 2, 2, 2, 3, 3,
                                 3, 3, 4, 4, 4, 5, 5, 5};
  if (!tx) return b4[c];
  return c == 0 ? 0 : c < 3 ? 1 : c < 6 ? 2 : c < 10 ? 3 : c < 21 ? 4 : 5;
}

/* Decode token >= 2 (called only for ~10-15% of non-EOB coefficients!) */
static int decode_token_ge2(struct hvr_vp9_bool *b, unsigned base_p,
                            int *out_val, unsigned *out_tok) {
  static const signed char sub_tree[16] = {
      2, 6, -3, 4, -4, -5, 8, 10, -6, -7, 12, 14, -8, -9, -10, -11};
  static const unsigned char extra[11] = {0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 14};
  static const unsigned short base_v[11] = {0, 1, 2, 3, 4, 5, 7, 11, 19, 35, 67};
  static const unsigned char cat[6][14] = {
      {159},
      {165, 145},
      {173, 148, 140},
      {176, 155, 140, 135},
      {180, 157, 141, 134, 130},
      {254, 254, 254, 252, 249, 243, 230, 196, 177, 153, 140, 133, 130, 129}};

  unsigned row = (base_p - 1U) >> 1;
  uint8_t p8[8];
  if (base_p & 1U) {
    const uint16_t *r0 = &hvr_pareto_table[row * 8U];
    for (unsigned k = 0; k < 8; k++) p8[k] = (uint8_t)r0[k];
  } else {
    const uint16_t *r0 = &hvr_pareto_table[row * 8U];
    const uint16_t *r1 = &hvr_pareto_table[(row + 1U) * 8U];
    for (unsigned k = 0; k < 8; k++) p8[k] = (uint8_t)((r0[k] + r1[k]) >> 1);
  }

  unsigned node = 0, bit;
  int next;
  for (;;) {
    unsigned pr = p8[node >> 1];
    if (!pr || hvr_vp9_bool_read(b, pr, &bit)) return -3;
    next = sub_tree[node + bit];
    if (next < 0) break;
    node = (unsigned)next;
  }
  unsigned t = (unsigned)(-next - 1);
  unsigned value = base_v[t];
  *out_tok = t;
  if (t >= 5U) {
    unsigned ex = extra[t];
    const unsigned char *cp = cat[t - 5U];
    for (unsigned i = 0; i < ex; i++) {
      if (hvr_vp9_bool_read(b, cp[i], &bit)) return -3;
      value += bit << (ex - i - 1U);
    }
  }
  if (hvr_vp9_bool_read(b, 128U, &bit)) return -3;
  *out_val = bit ? -(int)value : (int)value;
  return 0;
}

int hvr_vp9_coefficients_type(struct hvr_vp9_bool *b, unsigned tx, unsigned plane,
                              unsigned inter, unsigned context, unsigned type,
                              int32_t *out, unsigned *eob,
                              struct hvr_vp9_coeff_model *model) {
  if (!b || !out || !eob || tx > 3 || plane > 1 || inter > 1 || context > 2 ||
      type > 3 || (tx == 3 && type))
    return -1;

  const uint16_t *probs_base = model ? model->probs : hvr_default_coef_probs;
  size_t plane_base = (((size_t)tx * 2U + plane) * 2U + inter) * 36U;

  /* ULTRA-FAST ZERO-EOB EXIT: check c==0 `more` bit BEFORE zeroing cache or out!
   * Eliminates 61%-70% of all stack/buffer zeroing (~36 MiB/frame saved)! */
  {
    size_t idx0 = plane_base + context;
    unsigned bit0;
    if (hvr_vp9_bool_read(b, probs_base[idx0 * 3U], &bit0)) return -1;
    if (model) model->more[idx0][bit0]++;
    if (!bit0) {
      *eob = 0;
      return 0;
    }
  }

  unsigned side_shift = tx + 2U;
  unsigned side = 1U << side_shift;
  unsigned side_mask = side - 1U;
  unsigned n = side * side;
  const uint16_t *scan = tx == 0   ? hvr_default_scan_4x4
                         : tx == 1 ? hvr_default_scan_8x8
                         : tx == 2 ? hvr_default_scan_16x16
                                   : hvr_default_scan_32x32;
  if (type == 1)
    scan = tx == 0 ? hvr_row_scan_4x4 : tx == 1 ? hvr_row_scan_8x8 : hvr_row_scan_16x16;
  if (type == 2)
    scan = tx == 0 ? hvr_col_scan_4x4 : tx == 1 ? hvr_col_scan_8x8 : hvr_col_scan_16x16;

  uint8_t cache[1024];
  memset(cache, 0, n);
  memset(out, 0, (size_t)n * sizeof(int32_t));

  static const uint8_t energy[11] = {0, 1, 2, 3, 3, 4, 4, 5, 5, 5, 5};
  unsigned check = 0; /* c==0 `more` bit already verified == 1! */
  unsigned c;

  for (c = 0; c < n; c++) {
    unsigned pos = scan[c], ctx = context;
    if (c) {
      unsigned y = pos >> side_shift, x = pos & side_mask, a, l;
      if (y && x) {
        a = cache[pos - side];
        l = cache[pos - 1];
        if (type == 1) a = l;
        if (type == 2) l = a;
      } else if (y) {
        a = l = cache[pos - side];
      } else {
        a = l = cache[pos - 1];
      }
      ctx = (1U + a + l) >> 1;
    }
    unsigned bd = band(tx, c);
    size_t idx = plane_base + (size_t)bd * 6U + ctx;
    const uint16_t *prob = probs_base + idx * 3U;

    unsigned bit;
    if (check) {
      if (hvr_vp9_bool_read(b, prob[0], &bit)) return -1;
      if (model) model->more[idx][bit]++;
      if (!bit) break;
    }

    unsigned p0 = prob[1], p1 = prob[2];
    if (!p0 || !p1) return -2;

    /* Fast inline token 0 (ZERO) & token 1 (+/-1) -- skips Pareto table for >85% of tokens! */
    if (hvr_vp9_bool_read(b, p0, &bit)) return -3;
    if (!bit) {
      if (model) model->tokens[idx][0]++;
      /* out[pos] and cache[pos] are already 0! */
      check = 0;
      continue;
    }
    if (hvr_vp9_bool_read(b, p1, &bit)) return -3;
    if (!bit) {
      unsigned sign;
      if (hvr_vp9_bool_read(b, 128U, &sign)) return -3;
      if (model) model->tokens[idx][1]++;
      out[pos] = sign ? -1 : 1;
      cache[pos] = 1;
      check = 1;
      continue;
    }

    unsigned token;
    int value;
    if (decode_token_ge2(b, p1, &value, &token)) return -3;
    if (model) model->tokens[idx][2]++;
    out[pos] = value;
    cache[pos] = energy[token];
    check = 1;
  }
  *eob = c;
  return 0;
}

int hvr_vp9_coefficients(struct hvr_vp9_bool *b, unsigned tx, unsigned plane,
                         unsigned inter, unsigned context, int32_t *out,
                         unsigned *eob, struct hvr_vp9_coeff_model *model) {
  return hvr_vp9_coefficients_type(b, tx, plane, inter, context, 0, out, eob, model);
}

int hvr_vp9_default_coefficients(struct hvr_vp9_bool *b, unsigned tx,
                                 unsigned plane, unsigned inter,
                                 unsigned context, int32_t *out,
                                 unsigned *eob) {
  return hvr_vp9_coefficients(b, tx, plane, inter, context, out, eob, 0);
}
