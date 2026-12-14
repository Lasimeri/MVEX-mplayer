#include "vp9_keytile.h"
#include "vp9_bool.h"
#include "vp9_coeff.h"
#include "vp9_intra.h"
#include "vp9_partition.h"
#include "vp9_tables.h"
#include "vp9_transform.h"
#include "vp9_intertile.h"
#include <string.h>
#ifdef __KNC__
extern void mvex_vp9_add_res(uint8_t *dst, size_t ds, const int32_t *res, uint32_t side);
extern void mvex_vp9_add_dc(uint8_t *dst, size_t ds, int32_t dc_val, uint32_t side);
#endif
#define MI_MAX 512
#define NZ_MAX 1024
struct decoder {
  const struct hvr_vp9_key_header *h;
  struct hvr_vp9_bool b;
  uint8_t *p[3];
  size_t stride[3];
  unsigned miw, mih, tile_start, tx_mode;
  uint8_t apart[MI_MAX], lpart[8], askip[MI_MAX], lskip[8], atx[MI_MAX], ltx[8],
      amode[MI_MAX], lmode[8], anz[3][NZ_MAX], lnz[3][16];
  struct hvr_keytile_result *result;
  struct hvr_vp9_coeff_model *model;
  struct hvr_vp9_motion_grid *grid;
};
static int fail(struct decoder *d, unsigned reason, unsigned r, unsigned c,
                unsigned detail) {
  d->result->reason = reason;
  d->result->x = c * 8;
  d->result->y = r * 8;
  d->result->detail = detail;
  return -2;
}
static unsigned min_u(unsigned a, unsigned b) { return a < b ? a : b; }
static int qclip(int q) { return q < 0 ? 0 : q > 255 ? 255 : q; }
#ifndef __KNC__
static uint8_t clip(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
#endif
static unsigned mode_index(enum hvr_vp9_intra_mode m) {
  switch (m) {
  case HVR_DC:
    return 0;
  case HVR_VERTICAL:
    return 1;
  case HVR_HORIZONTAL:
    return 2;
  case HVR_D45:
    return 3;
  case HVR_D135:
    return 4;
  case HVR_D117:
    return 5;
  case HVR_D153:
    return 6;
  case HVR_D207:
    return 7;
  case HVR_D63:
    return 8;
  default:
    return 9;
  }
}
static unsigned log2u(unsigned v) {
  unsigned n = 0;
  while (v > 1) {
    v >>= 1;
    n++;
  }
  return n;
}
static int block(struct decoder *d, unsigned r, unsigned c, unsigned bw,
                 unsigned bh) {
  const struct hvr_vp9_key_header *h = d->h;
  d->result->reason = 30;
  d->result->x = c * 8;
  d->result->y = r * 8;
  unsigned avail_u = r > 0, avail_l = c > d->tile_start;
  static const uint8_t skip_p[3] = {192, 128, 64};
  unsigned skipctx =
               (avail_u ? d->askip[c] : 0) + (avail_l ? d->lskip[r & 7] : 0),
           skip;
  if (hvr_vp9_bool_read(&d->b, skip_p[skipctx], &skip))
    return -1;
  d->result->reason = 31;
  unsigned max_tx = min_u(log2u(min_u(bw, bh)) - 2, 3),
           tx = min_u(max_tx, d->tx_mode < 3 ? d->tx_mode : 3);
  if (d->tx_mode == 4 && max_tx) {
    static const uint8_t prob[4][2][3] = {{{0, 0, 0}, {0, 0, 0}},
                                          {{100, 0, 0}, {66, 0, 0}},
                                          {{20, 152, 0}, {15, 101, 0}},
                                          {{3, 136, 37}, {5, 52, 13}}};
    unsigned above = avail_u && !d->askip[c] ? d->atx[c] : max_tx,
             left = avail_l && !d->lskip[r & 7] ? d->ltx[r & 7] : max_tx;
    if (!avail_l)
      left = above;
    if (!avail_u)
      above = left;
    unsigned ctx = above + left > max_tx;
    tx = 0;
    for (unsigned i = 0; i < max_tx; i++) {
      unsigned bit;
      if (hvr_vp9_bool_read(&d->b, prob[max_tx][ctx][i], &bit))
        return -1;
      if (!bit)
        break;
      tx++;
    }
  }
  d->result->reason = 32;
  unsigned am = avail_u ? d->amode[c] : 0, lm = avail_l ? d->lmode[r & 7] : 0;
  uint8_t probs[9];
  for (unsigned i = 0; i < 9; i++)
    probs[i] = (uint8_t)hvr_kf_y_mode_probs[(am * 10 + lm) * 9 + i];
  enum hvr_vp9_intra_mode ym, uvm;
  if (hvr_vp9_intra_mode_read(&d->b, probs, &ym))
    return -1;
  unsigned yi = mode_index(ym);
  for (unsigned i = 0; i < 9; i++)
    probs[i] = (uint8_t)hvr_kf_uv_mode_probs[yi * 9 + i];
  if (hvr_vp9_intra_mode_read(&d->b, probs, &uvm))
    return -1;
  d->result->reason = 33;
  for (unsigned plane = 0; plane < 3; plane++) {
    unsigned sub = plane != 0, px = (c * 8) >> sub, py = (r * 8) >> sub,
             pw = bw >> sub, ph = bh >> sub;
    unsigned ptx = min_u(tx, log2u(min_u(pw, ph)) - 2), side = 4u << ptx,
             step = 1u << ptx;
    unsigned maxx = (d->miw * 8) >> sub, maxy = (d->mih * 8) >> sub;
    for (unsigned sy = 0; sy < ph; sy += side)
      for (unsigned sx = 0; sx < pw; sx += side) {
        unsigned xx = px + sx, yy = py + sy, eob = 0;
        if (xx < maxx && yy < maxy) {
          int have_l = avail_l || sx, have_a = avail_u || sy;
          uint8_t above[64], left[32];
          const uint8_t *above_row=have_a?d->p[plane]+(size_t)(yy-1)*d->stride[plane]:0;
          hvr_vp9_intra_above(above,side,above_row,xx,maxx,have_a,sx+side<pw,ptx);
          for (unsigned i = 0; i < side; i++)
            left[i] = have_l ? d->p[plane][(size_t)min_u(yy + i, maxy - 1) *
                                               d->stride[plane] +
                                           xx - 1]
                             : 129;
          uint8_t top =
              have_a && have_l
                  ? d->p[plane][(size_t)(yy - 1) * d->stride[plane] + xx - 1]
              : have_a ? 129
                       : 127;
          if (hvr_vp9_intra(d->p[plane] + (size_t)yy * d->stride[plane] + xx,
                            d->stride[plane], side, sub ? uvm : ym, above, left, top,
                            have_a, have_l))
            return -1;
          if (!skip) {
            unsigned a = 0, l = 0;
            for (unsigned i = 0; i < step; i++) {
              if (xx / 4 + i < maxx / 4 && xx / 4 + i < NZ_MAX)
                a |= d->anz[plane][xx / 4 + i];
              if (yy / 4 + i < maxy / 4)
                l |= d->lnz[plane][(yy / 4 + i) & 15];
            }
            int32_t coeff[1024], residual[1024];
            d->result->reason = 34;
            static const uint8_t types[10] = {0,1,2,3,0,1,1,3,2,2};
            unsigned type = sub || ptx == 3 ? 0 : types[ym];
            if (hvr_vp9_coefficients_type(&d->b, ptx, sub, 0, a + l, type,
                                          coeff, &eob, d->model))
              return -1;
            if (eob != 0) {
              int dc = qclip((int)h->base_qindex +
                             (sub ? h->uv_dc_delta : h->y_dc_delta)),
                  ac = qclip((int)h->base_qindex + (sub ? h->uv_ac_delta : 0));
              if (eob == 1 && type == 0) {
                int32_t dq = coeff[0] * hvr_dc_qlookup[dc];
                if (ptx == 3) dq /= 2;
                if (dq < -32768 || dq > 32767) return -1;
                int32_t t1 = (int32_t)(((int64_t)dq * 11585 + 8192) >> 14);
                int32_t t2 = (int32_t)(((int64_t)t1 * 11585 + 8192) >> 14);
                unsigned sh = (ptx == 0) ? 4U : (ptx == 1) ? 5U : 6U;
                int32_t dc_res = (t2 + (1 << (sh - 1))) >> sh;
                if (dc_res != 0) {
                  uint8_t *dp = d->p[plane] + (size_t)yy * d->stride[plane] + xx;
                  size_t st = d->stride[plane];
#ifdef __KNC__
                  mvex_vp9_add_dc(dp, st, dc_res, side);
#else
                  for (unsigned y = 0; y < side; y++) {
                    uint8_t *dr = dp + (size_t)y * st;
                    for (unsigned x = 0; x < side; x++) dr[x] = clip((int)dr[x] + dc_res);
                  }
#endif
                }
              } else {
                int dc_q = hvr_dc_qlookup[dc], ac_q = hvr_ac_qlookup[ac];
                if (ptx == 3) {
                  coeff[0] = (coeff[0] * dc_q) / 2;
                  for (unsigned i = 1; i < side * side; i++)
                    if (coeff[i]) coeff[i] = (coeff[i] * ac_q) / 2;
                } else {
                  coeff[0] *= dc_q;
                  for (unsigned i = 1; i < side * side; i++)
                    if (coeff[i]) coeff[i] *= ac_q;
                }
                d->result->reason = 35;
                if (hvr_vp9_inverse_transform(coeff, residual, side, type))
                  return -1;
                uint8_t *dp = d->p[plane] + (size_t)yy * d->stride[plane] + xx;
                size_t st = d->stride[plane];
#ifdef __KNC__
                mvex_vp9_add_res(dp, st, residual, side);
#else
                for (unsigned y = 0; y < side; y++) {
                  uint8_t *dr = dp + (size_t)y * st;
                  const int32_t *rr = residual + y * side;
                  for (unsigned x = 0; x < side; x++) dr[x] = clip((int)dr[x] + rr[x]);
                }
#endif
              }
            }
          }
        }
        for (unsigned i = 0; i < step; i++) {
          if (xx / 4 + i < NZ_MAX)
            d->anz[plane][xx / 4 + i] = (uint8_t)(eob != 0);
          d->lnz[plane][(yy / 4 + i) & 15] = (uint8_t)(eob != 0);
        }
      }
  }
  for (unsigned x = 0; x < bw / 8 && c + x < d->miw; x++) {
    d->askip[c + x] = (uint8_t)skip;
    d->atx[c + x] = (uint8_t)tx;
    d->amode[c + x] = (uint8_t)yi;
  }
  for (unsigned y = 0; y < bh / 8 && r + y < d->mih; y++) {
    unsigned j = (r + y) & 7;
    d->lskip[j] = (uint8_t)skip;
    d->ltx[j] = (uint8_t)tx;
    d->lmode[j] = (uint8_t)yi;
  }
  if(d->grid)for(unsigned y=0;y<bh/8&&r+y<d->mih;y++)for(unsigned x=0;x<bw/8&&c+x<d->miw;x++){
    struct hvr_vp9_motion_cell *cell=&d->grid->cells[(size_t)(r+y)*d->grid->width+c+x];
    memset(cell,0,sizeof *cell);cell->valid=1;cell->ref[0]=4;cell->ref[1]=3;cell->mode=4;
    cell->block_width=(uint8_t)bw;cell->block_height=(uint8_t)bh;cell->tx_size=(uint8_t)tx;cell->skip=(uint8_t)skip;
  }
  d->result->blocks++;
  return 0;
}
static int partition(struct decoder *d, unsigned r, unsigned c, unsigned log) {
  if (r >= d->mih || c >= d->miw)
    return 0;
  unsigned count = 1u << (log - 3), half = count / 2, rows = r + half < d->mih,
           cols = c + half < d->miw, above = 0, left = 0;
  for (unsigned i = 0; i < count; i++) {
    if (c + i < d->miw)
      above |= d->apart[c + i];
    left |= d->lpart[(r + i) & 7];
  }
  unsigned bit = 1u << (6 - log);
  enum hvr_partition part;
  d->result->reason = 20;
  d->result->x = c * 8;
  d->result->y = r * 8;
  if (hvr_vp9_key_partition(&d->b, log, !!(above & bit), !!(left & bit), rows,
                            cols, &part))
    return -1;
  unsigned side = 1u << log;
  int ret = 0;
  if (log == 3 && part != HVR_PART_NONE)
    return fail(d, 4, r, c, part);
  if (part == HVR_PART_NONE)
    ret = block(d, r, c, side, side);
  else if (part == HVR_PART_HORZ) {
    ret = block(d, r, c, side, side / 2);
    if (!ret && rows)
      ret = block(d, r + half, c, side, side / 2);
  } else if (part == HVR_PART_VERT) {
    ret = block(d, r, c, side / 2, side);
    if (!ret && cols)
      ret = block(d, r, c + half, side / 2, side);
  } else {
    ret = partition(d, r, c, log - 1);
    if (!ret)
      ret = partition(d, r, c + half, log - 1);
    if (!ret)
      ret = partition(d, r + half, c, log - 1);
    if (!ret)
      ret = partition(d, r + half, c + half, log - 1);
  }
  if (ret)
    return ret;
  if (part != HVR_PART_SPLIT) {
    unsigned bw = part == HVR_PART_VERT ? side / 2 : side,
             bh = part == HVR_PART_HORZ ? side / 2 : side;
    uint8_t a = 15 >> log2u(bw / 4), l = 15 >> log2u(bh / 4);
    for (unsigned i = 0; i < count; i++) {
      if (c + i < d->miw)
        d->apart[c + i] = a;
      d->lpart[(r + i) & 7] = l;
    }
  }
  return 0;
}
int hvr_vp9_keytile_model(const uint8_t *data, size_t size,
                    const struct hvr_vp9_key_header *h, unsigned tx_mode,
                    unsigned x0, unsigned x1, uint8_t *planes[3],
                    const size_t strides[3],
                    struct hvr_keytile_result *result,
                    struct hvr_vp9_coeff_model *model,
                    struct hvr_vp9_motion_grid *filter_grid) {
  if (!result)
    return -1;
  memset(result, 0, sizeof *result);
  if (!data || !h || !planes || !strides || !planes[0] || !planes[1] ||
      !planes[2] || h->frame.profile != 0 || h->segmentation_enabled ||
      !h->frame.width || !h->frame.height || h->frame.width > 4096 ||
      h->frame.height > 4096 || x0 >= x1 || x1 > h->frame.width || (x0 % 64) ||
      (x1 % 64) || tx_mode > 4 || strides[0] < ((h->frame.width + 63) & ~63u) ||
      strides[1] < (((h->frame.width + 63) & ~63u) / 2) ||
      strides[2] < (((h->frame.width + 63) & ~63u) / 2))
    return -1;
  struct decoder d;
  memset(&d, 0, sizeof d);
  d.h = h;
  d.miw = (h->frame.width + 7) / 8;
  d.mih = (h->frame.height + 7) / 8;
  if(filter_grid&&(!filter_grid->cells||filter_grid->width!=d.miw||filter_grid->height!=d.mih))return -1;
  d.tile_start = x0 / 8;
  d.tx_mode = tx_mode;
  d.result = result;
  d.model = model;
  d.grid = filter_grid;
  for (unsigned i = 0; i < 3; i++) {
    d.p[i] = planes[i];
    d.stride[i] = strides[i];
  }
  result->reason = 10;
  if (hvr_vp9_bool_init(&d.b, data, size))
    return -1;
  for (unsigned r = 0; r < d.mih; r += 8) {
    memset(d.lpart, 0, sizeof d.lpart);
    memset(d.lnz, 0, sizeof d.lnz);
    for (unsigned c = x0 / 8; c < x1 / 8; c += 8) {
      int rc = partition(&d, r, c, 6);
      if (rc)
        return rc;
      result->superblocks++;
    }
  }
  result->reason = 0;
  result->x = 0;
  result->y = 0;
  return 0;
}
int hvr_vp9_keytile(const uint8_t *data, size_t size,
                    const struct hvr_vp9_key_header *h, unsigned tx_mode,
                    unsigned x0, unsigned x1, uint8_t *planes[3],
                    const size_t strides[3], struct hvr_keytile_result *result) {
  return hvr_vp9_keytile_model(data, size, h, tx_mode, x0, x1, planes, strides,
                              result, 0, 0);
}
