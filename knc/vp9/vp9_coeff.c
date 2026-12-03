#include "vp9_coeff.h"
#include "vp9_tables.h"
#include "vp9_token.h"
#include <string.h>
void hvr_vp9_coeff_model_clear_counts(struct hvr_vp9_coeff_model *m) {
  memset(m->more, 0, sizeof m->more);
  memset(m->tokens, 0, sizeof m->tokens);
}
void hvr_vp9_coeff_model_merge_counts(struct hvr_vp9_coeff_model *dst,const struct hvr_vp9_coeff_model *src){
 for(unsigned i=0;i<HVR_VP9_COEFF_CONTEXTS;i++){
  for(unsigned j=0;j<2;j++)dst->more[i][j]+=src->more[i][j];
  for(unsigned j=0;j<3;j++)dst->tokens[i][j]+=src->tokens[i][j];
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
    /* Unused band-zero contexts have zero default probabilities. */
    if (!p[0] || !p[1] || !p[2]) continue;
    p[0] = (uint16_t)merge(p[0], m->more[i][0], m->more[i][1], factor);
    p[1] = (uint16_t)merge(p[1], t[0], (uint64_t)t[1] + t[2], factor);
    p[2] = (uint16_t)merge(p[2], t[1], t[2], factor);
  }
}
static unsigned band(unsigned tx, unsigned c) {
  static const uint8_t b4[16] = {0, 1, 1, 2, 2, 2, 3, 3,
                                 3, 3, 4, 4, 4, 5, 5, 5};
  if (!tx)
    return b4[c];
  return c == 0 ? 0 : c < 3 ? 1 : c < 6 ? 2 : c < 10 ? 3 : c < 21 ? 4 : 5;
}
int hvr_vp9_coefficients_type(struct hvr_vp9_bool *b, unsigned tx, unsigned plane,
                         unsigned inter, unsigned context, unsigned type,
                         int32_t *out, unsigned *eob, struct hvr_vp9_coeff_model *model) {
  if (!b || !out || !eob || tx > 3 || plane > 1 || inter > 1 || context > 2 || type>3 || (tx==3 && type))
    return -1;
  unsigned side = 4u << tx, n = side * side;
  const uint16_t *scan = tx == 0   ? hvr_default_scan_4x4
                         : tx == 1 ? hvr_default_scan_8x8
                         : tx == 2 ? hvr_default_scan_16x16
                                   : hvr_default_scan_32x32;
  if(type==1)scan=tx==0?hvr_row_scan_4x4:tx==1?hvr_row_scan_8x8:hvr_row_scan_16x16;
  if(type==2)scan=tx==0?hvr_col_scan_4x4:tx==1?hvr_col_scan_8x8:hvr_col_scan_16x16;
  uint8_t cache[1024] = {0};
  for (unsigned i = 0; i < n; i++)
    out[i] = 0;
  unsigned check = 1, c;
  static const uint8_t energy[11] = {0, 1, 2, 3, 3, 4, 4, 5, 5, 5, 5};
  for (c = 0; c < n; c++) {
    unsigned pos = scan[c], ctx = context;
    if (c) {
      unsigned y = pos / side, x = pos % side, a, l;
      if (y && x) {
        a = cache[pos - side];
        l = cache[pos - 1];
        if(type==1)a=l;
        if(type==2)l=a;
      } else if (y) {
        a = l = cache[pos - side];
      } else {
        a = l = cache[pos - 1];
      }
      ctx = (1 + a + l) >> 1;
    }
    unsigned bd = band(tx, c);
    size_t index =
        (((((size_t)tx * 2 + plane) * 2 + inter) * 6 + bd) * 6 + ctx) * 3;
    const uint16_t *prob = (model ? model->probs : hvr_default_coef_probs) + index;
    unsigned bit;
    if (check) {
      if (hvr_vp9_bool_read(b, prob[0], &bit))
        return -1;
      if (model) model->more[index / 3][bit]++;
      if (!bit)
        break;
    }
    unsigned base = prob[2];
    if (!prob[1] || !base)
      return -2;
    uint8_t p[10];
    p[0] = prob[1];
    p[1] = base;
    unsigned row = (base - 1) / 2;
    for (unsigned k = 0; k < 8; k++) {
      unsigned a = hvr_pareto_table[row * 8 + k];
      p[k + 2] =
          (uint8_t)((base & 1) ? a
                               : (a + hvr_pareto_table[(row + 1) * 8 + k]) / 2);
    }
    unsigned token;
    int value;
    if (hvr_vp9_token(b, p, 8, &value, &token))
      return -3;
    if (model) model->tokens[index / 3][token < 2 ? token : 2]++;
    out[pos] = value;
    cache[pos] = energy[token];
    check = token != 0;
  }
  *eob = c;
  return 0;
}
int hvr_vp9_coefficients(struct hvr_vp9_bool *b,unsigned tx,unsigned plane,
                         unsigned inter,unsigned context,int32_t *out,
                         unsigned *eob,struct hvr_vp9_coeff_model *model){
  return hvr_vp9_coefficients_type(b,tx,plane,inter,context,0,out,eob,model);
}
int hvr_vp9_default_coefficients(struct hvr_vp9_bool *b, unsigned tx,
                                 unsigned plane, unsigned inter,
                                 unsigned context, int32_t *out,
                                 unsigned *eob) {
  return hvr_vp9_coefficients(b, tx, plane, inter, context, out, eob, 0);
}
