#include "vp9_intertile.h"
#include "vp9_bool.h"
#include "vp9_coeff.h"
#include "vp9_intra.h"
#include "vp9_partition.h"
#include "vp9_prob.h"
#include "vp9_mv.h"
#include "vp9_inter_predict.h"
#include "vp9_tables.h"
#include "vp9_transform.h"
#include <string.h>
#ifdef __KNC__
#include <immintrin.h>
extern void mvex_vp9_avg_pred(uint8_t *dst, size_t ds,
                              const uint8_t *p0, size_t s0,
                              const uint8_t *p1, size_t s1,
                              uint32_t w, uint32_t h);
extern void mvex_vp9_add_res(uint8_t *dst, size_t ds, const int32_t *res, uint32_t side);
extern void mvex_vp9_add_dc(uint8_t *dst, size_t ds, int32_t dc_val, uint32_t side);
#endif
#ifdef HVR_TRACE
#include <stdio.h>
extern int hvr_trace_frame;
#define TRACE(...) do { if(hvr_trace_frame) fprintf(stderr,__VA_ARGS__); } while(0)
#else
#define TRACE(...) ((void)0)
#endif
#define MI_MAX 512
#define NZ_MAX 1024
struct decoder {
  const struct hvr_vp9_key_header *h;
  const struct hvr_vp9_inter_header *inter;
  struct hvr_vp9_bool b;
  uint8_t *p[3];
  const uint8_t *ref[3][3];
  size_t stride[3];
  unsigned miw, mih, tile_start, tile_end, tx_mode, reference_mode;
  uint8_t apart[MI_MAX], lpart[8], askip[MI_MAX], lskip[8], atx[MI_MAX], ltx[8],
      amode[MI_MAX], lmode[8], anz[3][NZ_MAX], lnz[3][16];
  uint8_t known[16][MI_MAX], filters[16][MI_MAX];
  uint8_t refs_a[16][MI_MAX], refs_b[16][MI_MAX];
  uint8_t motion_modes[16][MI_MAX];
  struct hvr_intertile_result *result;
  struct hvr_vp9_coeff_model *model;
  struct hvr_vp9_noncoef_model *noncoef;
  struct hvr_vp9_motion_grid *motion;
  const struct hvr_vp9_motion_grid *previous;
};
static int read_branch(struct decoder *d, unsigned fallback,
                       struct hvr_vp9_branch *branch, unsigned *bit) {
  if (hvr_vp9_bool_read(&d->b, branch ? branch->p : fallback, bit)) return -1;
  if (branch) branch->count[*bit]++;
  return 0;
}
#define BR(d, field) ((d)->noncoef ? &(d)->noncoef->field : 0)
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
static unsigned log2u(unsigned v) {
  unsigned n = 0;
  while (v > 1) {
    v >>= 1;
    n++;
  }
  return n;
}
struct refs { unsigned a, b; };
static int single(struct refs r) { return r.b == 3; }
static int contains(struct refs r, unsigned v) { return r.a == v || r.b == v; }
static unsigned single_ctx(struct refs a, struct refs l, int au, int al,
                           unsigned second) {
  if (!au && !al) return 2;
  if (!au || !al) {
    struct refs n = au ? a : l;
    if (n.a == 4) return 2;
    if (!second) return single(n) ? 4 * (n.a == 0) : 1 + contains(n, 0);
    if (single(n) && n.a == 0) return 2;
    return single(n) ? 4 * (n.a == 1) : 3 * contains(n, 1);
  }
  if (a.a==4 || l.a==4) {
    if (a.a==4 && l.a==4) return 2;
    struct refs n=a.a==4?l:a;
    if(!second)return single(n)?4*(n.a==0):1+contains(n,0);
    if(single(n))return n.a==0?3:4*(n.a==1);
    return 1+2*contains(n,1);
  }
  int as = single(a), ls = single(l);
  if (!second) {
    if (as && ls) return 2 * (a.a == 0) + 2 * (l.a == 0);
    if (!as && !ls) return 1 + (contains(a, 0) || contains(l, 0));
    struct refs s = as ? a : l, c = as ? l : a;
    return s.a == 0 ? 3 + contains(c, 0) : contains(c, 0);
  }
  if (as && ls) {
    if (a.a == 0 && l.a == 0) return 3;
    if (a.a == 0) return 4 * (l.a == 1);
    if (l.a == 0) return 4 * (a.a == 1);
    return 2 * (a.a == 1) + 2 * (l.a == 1);
  }
  if (!as && !ls)
    return a.a == l.a && a.b == l.b ? 3 * contains(a, 1) : 2;
  struct refs s = as ? a : l, c = as ? l : a;
  return s.a == 1 ? 3 + contains(c, 1)
       : s.a == 2 ? contains(c, 1) : 1 + 2 * contains(c, 1);
}
static unsigned comp_mode_ctx(struct refs a, struct refs l, int au, int al,
                              unsigned fixed) {
  if (!au && !al) return 1;
  if (!au || !al) {
    struct refs n = au ? a : l;
    return single(n) ? n.a == fixed : 3;
  }
  if (single(a) && single(l)) return (a.a == fixed) ^ (l.a == fixed);
  if (single(a)) return 2 + (a.a == fixed || a.a == 4);
  if (single(l)) return 2 + (l.a == fixed || l.a == 4);
  return 4;
}
static unsigned comp_ref_ctx(struct refs a, struct refs l, int au, int al,
                             unsigned fixed, unsigned v0, unsigned v1) {
  if (!au && !al) return 2;
  if (!au || !al) {
    struct refs n = au ? a : l;
    if(n.a==4)return 2;
    unsigned v = single(n) ? n.a : n.a == fixed ? n.b : n.a;
    return (single(n) ? 3 : 4) * (v != v1);
  }
  if(a.a==4 || l.a==4){
    if(a.a==4 && l.a==4)return 2;
    struct refs n=a.a==4?l:a;
    unsigned v=single(n)?n.a:n.a==fixed?n.b:n.a;
    return 1+2*(v!=v1);
  }
  int as = single(a), ls = single(l);
  unsigned av = as ? a.a : a.a == fixed ? a.b : a.a;
  unsigned lv = ls ? l.a : l.a == fixed ? l.b : l.a;
  if (av == lv && av == v1) return 0;
  if (as && ls) {
    if ((av == fixed && lv == v0) || (lv == fixed && av == v0)) return 4;
    return av == lv ? 3 : 1;
  }
  if (as || ls) {
    unsigned cv = ls ? av : lv, sv = as ? av : lv;
    if (cv == v1 && sv != v1) return 1;
    if (sv == v1 && cv != v1) return 2;
    return 4;
  }
  return av == lv ? 4 : 2;
}
struct mv { int row,col; };
static int clamp_int(int v,int lo,int hi){return v<lo?lo:v>hi?hi:v;}
static void add_mv(struct mv out[2],unsigned *count,int row,int col){
  if(*count>=2||(*count&&out[0].row==row&&out[0].col==col))return;
  out[*count].row=row;out[*count].col=col;(*count)++;
}
static void candidate(const struct decoder *d,const struct hvr_vp9_motion_cell *cell,
                      unsigned target,int different,struct mv out[2],unsigned *count){
  if(!cell||!cell->valid)return;
  for(unsigned j=0;j<2;j++){
    unsigned rf=cell->ref[j];if(rf>=3)continue;
    if((rf!=target)!=different)continue;
    if(different && j==1 && cell->row[0]==cell->row[1] && cell->col[0]==cell->col[1])continue;
    int row=cell->row[j],col=cell->col[j];
    if(different && d->inter->sign_bias[rf]!=d->inter->sign_bias[target]){row=-row;col=-col;}
    add_mv(out,count,row,col);
    if(!different)return;
  }
}
static int shape_index(unsigned w,unsigned h){
  if(w==8&&h==8)return 0;
  if(w==8&&h==16)return 1;
  if(w==16&&h==8)return 2;
  if(w==16&&h==16)return 3;
  if(w==16&&h==32)return 4;
  if(w==32&&h==16)return 5;
  if(w==32&&h==32)return 6;
  if(w==32&&h==64)return 7;
  if(w==64&&h==32)return 8;
  return w==64&&h==64?9:-1;
}
static int find_mvs(struct decoder *d,unsigned r,unsigned c,unsigned bw,unsigned bh,
                    unsigned ref,struct mv out[2]){
  static const int8_t offsets[10][8][2]={
    {{-1,0},{0,-1},{-1,-1},{-2,0},{0,-2},{-2,-1},{-1,-2},{-2,-2}},
    {{0,-1},{-1,0},{1,-1},{-1,-1},{0,-2},{-2,0},{-2,-1},{-1,-2}},
    {{-1,0},{0,-1},{-1,1},{-1,-1},{-2,0},{0,-2},{-1,-2},{-2,-1}},
    {{-1,0},{0,-1},{-1,1},{1,-1},{-1,-1},{-3,0},{0,-3},{-3,-3}},
    {{0,-1},{-1,0},{2,-1},{-1,-1},{-1,1},{0,-3},{-3,0},{-3,-3}},
    {{-1,0},{0,-1},{-1,2},{-1,-1},{1,-1},{-3,0},{0,-3},{-3,-3}},
    {{-1,1},{1,-1},{-1,2},{2,-1},{-1,-1},{-3,0},{0,-3},{-3,-3}},
    {{0,-1},{-1,0},{4,-1},{-1,2},{-1,-1},{0,-3},{-3,0},{2,-1}},
    {{-1,0},{0,-1},{-1,4},{2,-1},{-1,-1},{-3,0},{0,-3},{-1,2}},
    {{-1,3},{3,-1},{-1,4},{4,-1},{-1,-1},{-1,0},{0,-1},{-1,6}}
  };
  out[0]=(struct mv){0,0};out[1]=(struct mv){0,0};
  if(!d->motion)return 0;
  int shape=shape_index(bw,bh);if(shape<0)return -1;
  const struct hvr_vp9_motion_cell *cells[8]={0},*prev=0;unsigned count=0;
  for(unsigned i=0;i<8;i++){
    int rr=(int)r+offsets[shape][i][0],cc=(int)c+offsets[shape][i][1];
    if(rr>=0&&rr<(int)d->mih&&cc>=(int)d->tile_start&&cc<(int)d->tile_end)
      cells[i]=&d->motion->cells[(size_t)rr*d->motion->width+cc];
  }
  if(d->previous)prev=&d->previous->cells[(size_t)r*d->previous->width+c];
  for(unsigned i=0;i<8;i++)candidate(d,cells[i],ref,0,out,&count);
  candidate(d,prev,ref,0,out,&count);
  for(unsigned i=0;i<8;i++)candidate(d,cells[i],ref,1,out,&count);
  candidate(d,prev,ref,1,out,&count);
  for(unsigned i=0;i<2;i++){
    int row=clamp_int(out[i].row,-(int)r*64-128,((int)d->mih-(int)(bh/8)-(int)r)*64+128);
    int col=clamp_int(out[i].col,-(int)c*64-128,((int)d->miw-(int)(bw/8)-(int)c)*64+128);
    int hp=d->inter->high_precision_mv && (row<0?-row:row)<64 && (col<0?-col:col)<64;
    if(!hp){if(row&1)row+=row>0?-1:1;if(col&1)col+=col>0?-1:1;}
    out[i].row=clamp_int(row,-(int)r*64-1248,((int)d->mih-(int)(bh/8)-(int)r)*64+1248);
    out[i].col=clamp_int(col,-(int)c*64-1248,((int)d->miw-(int)(bw/8)-(int)c)*64+1248);
  }
  return 0;
}
static int intra_mode(struct decoder *d, unsigned group, int uv,
                      enum hvr_vp9_intra_mode *mode) {
  static const int8_t tree[18]={-1,2,-4,4,-2,6,8,12,-3,10,-8,-7,-5,14,-6,16,-9,-10};
  unsigned node=0,bit;
  for(;;){
    unsigned p=uv?hvr_default_uv_mode_probs[group*9+node/2]:hvr_default_y_mode_probs[group*9+node/2];
    struct hvr_vp9_branch *branch=uv?BR(d,uv_mode[group][node/2]):BR(d,intra_mode[group][node/2]);
    if(read_branch(d,p,branch,&bit))return -1;
    int next=tree[node+bit];if(next<0){*mode=(enum hvr_vp9_intra_mode)(-next-1);return 0;}node=(unsigned)next;
  }
}
static unsigned intra_index(enum hvr_vp9_intra_mode m){
  static const uint8_t indices[10]={0,1,2,9,3,8,5,4,6,7};return indices[m];
}
static int intra_block(struct decoder *d, unsigned r, unsigned c, unsigned bw,
                       unsigned bh, unsigned skip, unsigned tx) {
  unsigned group=log2u(min_u(bw,bh))-2;
  if(group>3)group=3;
  enum hvr_vp9_intra_mode ym,uv;
  if(intra_mode(d,group,0,&ym)||intra_mode(d,intra_index(ym),1,&uv))return -1;
  unsigned avail_u=r>0,avail_l=c>d->tile_start;
  for(unsigned plane=0;plane<3;plane++){
    unsigned sub=plane!=0,px=(c*8)>>sub,py=(r*8)>>sub,pw=bw>>sub,ph=bh>>sub;
    unsigned ptx=min_u(tx,log2u(min_u(pw,ph))-2),side=4u<<ptx,step=1u<<ptx;
    unsigned maxx=(d->miw*8)>>sub,maxy=(d->mih*8)>>sub;
    for(unsigned sy=0;sy<ph;sy+=side)for(unsigned sx=0;sx<pw;sx+=side){
      unsigned xx=px+sx,yy=py+sy,eob=0;
      if(xx<maxx && yy<maxy){
        int have_l=avail_l||sx,have_a=avail_u||sy;uint8_t above[64],left[32];
        const uint8_t *above_row=have_a?d->p[plane]+(size_t)(yy-1)*d->stride[plane]:0;
        hvr_vp9_intra_above(above,side,above_row,xx,maxx,have_a,sx+side<pw,ptx);
        for(unsigned i=0;i<side;i++)left[i]=have_l?d->p[plane][(size_t)min_u(yy+i,maxy-1)*d->stride[plane]+xx-1]:129;
        uint8_t top=have_a&&have_l?d->p[plane][(size_t)(yy-1)*d->stride[plane]+xx-1]:have_a?129:127;
        enum hvr_vp9_intra_mode mode=sub?uv:ym;
        if(hvr_vp9_intra(d->p[plane]+(size_t)yy*d->stride[plane]+xx,d->stride[plane],side,mode,above,left,top,have_a,have_l))return -1;
        if(!skip){
          static const uint8_t types[10]={0,1,2,3,0,1,1,3,2,2};
          unsigned type=sub||ptx==3?0:types[ym];
          unsigned a=0,l=0;for(unsigned i=0;i<step;i++){
            if(xx/4+i<maxx/4 && xx/4+i<NZ_MAX)a|=d->anz[plane][xx/4+i];
            if(yy/4+i<maxy/4)l|=d->lnz[plane][(yy/4+i)&15];
          }
          int32_t coeff[1024],residual[1024];
          if(hvr_vp9_coefficients_type(&d->b,ptx,sub,0,a+l,type,coeff,&eob,d->model))return -1;
          if(eob!=0){
            int dc=qclip((int)d->h->base_qindex+(sub?d->h->uv_dc_delta:d->h->y_dc_delta));
            int ac=qclip((int)d->h->base_qindex+(sub?d->h->uv_ac_delta:0));
            if(eob==1 && type==0){
              int32_t dq=coeff[0]*hvr_dc_qlookup[dc];
              if(ptx==3) dq/=2;
              if(dq<-32768||dq>32767)return -1;
              int32_t t1=(int32_t)(((int64_t)dq*11585+8192)>>14);
              int32_t t2=(int32_t)(((int64_t)t1*11585+8192)>>14);
              unsigned sh=(ptx==0)?4U:(ptx==1)?5U:6U;
              int32_t dc_res=(t2+(1<<(sh-1)))>>sh;
              if(dc_res!=0){
                uint8_t *dp=d->p[plane]+(size_t)yy*d->stride[plane]+xx;
                size_t st=d->stride[plane];
#ifdef __KNC__
                mvex_vp9_add_dc(dp,st,dc_res,side);
#else
                for(unsigned y=0;y<side;y++){
                  uint8_t *dr=dp+(size_t)y*st;
                  for(unsigned x=0;x<side;x++) dr[x]=clip((int)dr[x]+dc_res);
                }
#endif
              }
            }else{
              int dc_q=hvr_dc_qlookup[dc], ac_q=hvr_ac_qlookup[ac];
              if(ptx==3){
                coeff[0]=(coeff[0]*dc_q)/2;
                for(unsigned i=1;i<side*side;i++) if(coeff[i]) coeff[i]=(coeff[i]*ac_q)/2;
              }else{
                coeff[0]*=dc_q;
                for(unsigned i=1;i<side*side;i++) if(coeff[i]) coeff[i]*=ac_q;
              }
              if(hvr_vp9_inverse_transform(coeff,residual,side,type))return -1;
              uint8_t *dp=d->p[plane]+(size_t)yy*d->stride[plane]+xx;
              size_t st=d->stride[plane];
#ifdef __KNC__
              mvex_vp9_add_res(dp,st,residual,side);
#else
              for(unsigned y=0;y<side;y++){
                uint8_t *dr=dp+(size_t)y*st;
                const int32_t *rr=residual+y*side;
                for(unsigned x=0;x<side;x++) dr[x]=clip((int)dr[x]+rr[x]);
              }
#endif
            }
          }
        }
      }
      for(unsigned i=0;i<step;i++){if(xx/4+i<NZ_MAX)d->anz[plane][xx/4+i]=eob!=0;d->lnz[plane][(yy/4+i)&15]=eob!=0;}
    }
  }
  for(unsigned x=0;x<bw/8&&c+x<d->miw;x++){d->askip[c+x]=skip;d->atx[c+x]=tx;}
  for(unsigned y=0;y<bh/8&&r+y<d->mih;y++){d->lskip[(r+y)&7]=skip;d->ltx[(r+y)&7]=tx;}
  for(unsigned y=0;y<bh/8&&r+y<d->mih;y++)for(unsigned x=0;x<bw/8&&c+x<d->miw;x++){
    d->known[(r+y)&15][c+x]=1;d->refs_a[(r+y)&15][c+x]=4;d->refs_b[(r+y)&15][c+x]=3;
    d->motion_modes[(r+y)&15][c+x]=4;d->filters[(r+y)&15][c+x]=3;
    if(d->motion){struct hvr_vp9_motion_cell *cell=&d->motion->cells[(size_t)(r+y)*d->motion->width+c+x];
      memset(cell,0,sizeof *cell);cell->valid=1;cell->ref[0]=4;cell->ref[1]=3;cell->mode=4;}
    if(d->motion){struct hvr_vp9_motion_cell *cell=&d->motion->cells[(size_t)(r+y)*d->motion->width+c+x];
      cell->block_width=bw;cell->block_height=bh;cell->tx_size=tx;cell->skip=skip;}
  }
  d->result->blocks++;return 0;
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
  if (read_branch(d, skip_p[skipctx], BR(d, skip[skipctx]), &skip))
    return -1;
  unsigned is_inter;
  unsigned above_intra=avail_u && d->refs_a[(r-1)&15][c]==4;
  unsigned left_intra=avail_l && d->refs_a[r&15][c-1]==4;
  unsigned interctx=avail_u&&avail_l?(above_intra&&left_intra?3:above_intra||left_intra):
                    avail_u||avail_l?2*(avail_u?above_intra:left_intra):0;
  if (read_branch(d, hvr_default_is_inter_prob[interctx], BR(d, is_inter[interctx]), &is_inter))
    return -1;
  d->result->reason = 31;
  unsigned max_tx = min_u(log2u(min_u(bw, bh)) - 2, 3),
           tx = min_u(max_tx, d->tx_mode < 3 ? d->tx_mode : 3);
  if (d->tx_mode == 4 && max_tx && (!skip || !is_inter)) {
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
      if (read_branch(d, prob[max_tx][ctx][i], BR(d, tx[max_tx][ctx][i]), &bit))
        return -1;
      if (!bit)
        break;
      tx++;
    }
  }
  if (!is_inter) {TRACE("intra x=%u y=%u %ux%u skip=%u tx=%u bit=%zu\n",c*8,r*8,bw,bh,skip,tx,d->b.bit);return intra_block(d,r,c,bw,bh,skip,tx);}
  d->result->reason = 32;
  struct refs a = {3,3}, l = {3,3};
  if (avail_u) { a.a=d->refs_a[(r-1)&15][c]; a.b=d->refs_b[(r-1)&15][c]; }
  if (avail_l) { l.a=d->refs_a[r&15][c-1]; l.b=d->refs_b[r&15][c-1]; }
  unsigned fixed, var0, var1;
  if (d->inter->sign_bias[0] == d->inter->sign_bias[1]) {
    fixed=2; var0=0; var1=1;
  } else if (d->inter->sign_bias[0] == d->inter->sign_bias[2]) {
    fixed=1; var0=0; var1=2;
  } else { fixed=0; var0=1; var1=2; }
  struct refs current = {0,3};
  unsigned bit;
  if (d->reference_mode == 2) {
    static const uint8_t comp_probs[5] = {239,183,119,96,41};
    unsigned ctx = comp_mode_ctx(a,l,avail_u,avail_l,fixed);
    if (read_branch(d, comp_probs[ctx], BR(d, comp_mode[ctx]), &bit)) return -1;
  } else bit = 0;
  if (bit) {
    static const uint8_t comp_probs[5] = {50,126,123,221,226};
    unsigned ctx = comp_ref_ctx(a,l,avail_u,avail_l,fixed,var0,var1);
    if (read_branch(d, comp_probs[ctx], BR(d, comp_ref[ctx]), &bit)) return -1;
    unsigned variable = bit ? var1 : var0;
    if (d->inter->sign_bias[fixed]) { current.a=variable; current.b=fixed; }
    else { current.a=fixed; current.b=variable; }
  } else {
    unsigned ctx=single_ctx(a,l,avail_u,avail_l,0);
    if (read_branch(d, hvr_default_single_ref_prob[ctx * 2], BR(d, single_ref[ctx][0]), &bit))
      return -1;
    if (bit) {
      ctx=single_ctx(a,l,avail_u,avail_l,1);
      if (read_branch(d, hvr_default_single_ref_prob[ctx * 2 + 1], BR(d, single_ref[ctx][1]), &bit))
        return -1;
      current.a = bit ? 2 : 1;
    }
  }
  for (unsigned i=0;i<3;i++)
    if (!d->ref[current.a][i] || (current.b != 3 && !d->ref[current.b][i]))
      return fail(d, 6, r, c, current.a * 4 + current.b);
  struct mv choices[2][2],vectors[2]={{0,0},{0,0}};
  if(find_mvs(d,r,c,bw,bh,current.a,choices[0]) ||
     (current.b!=3 && find_mvs(d,r,c,bw,bh,current.b,choices[1])))return -1;
  /* The first two mode-context neighbors depend on the block shape. */
  int ar = -1, ac = 0, lr = 0, lc = -1;
  if (bw == 64 && bh == 64) { ac = 3; lr = 3; }
  else if (bw == 32 && bh == 32) { ac = 1; lr = 1; }
  else if (bw == 32 && bh == 64) { ar = 0; ac = -1; lr = -1; lc = 0; }
  else if (bw == 16 && bh == 32) { ar = 0; ac = -1; lr = -1; lc = 0; }
  else if (bw == 8 && bh == 16) { ar = 0; ac = -1; lr = -1; lc = 0; }
  int rr[2] = {(int)r + ar, (int)r + lr};
  int cc[2] = {(int)c + ac, (int)c + lc};
  unsigned counter = 0;
  for (unsigned i = 0; i < 2; i++)
    if (rr[i] >= 0 && rr[i] < (int)d->mih && cc[i] >= (int)d->tile_start &&
        cc[i] < (int)d->tile_end) {
      if (!d->known[(unsigned)rr[i] & 15][cc[i]])
        return fail(d, 7, r, c, i);
      unsigned m=d->motion_modes[(unsigned)rr[i] & 15][cc[i]];
      counter += m==4?9:m==0?3:m==3?1:0;
    }
  unsigned mode_ctx = counter==18?6:counter>=9?5:counter==6?0:counter==3?1:
                      counter==1||counter==4?3:counter==2?4:2;
  unsigned motion_mode = 0;
  for (unsigned i=0;i<3;i++) {
    if (read_branch(d, hvr_default_inter_mode_probs[mode_ctx * 3 + i], BR(d, inter_mode[mode_ctx][i]), &bit))
      return -1;
    if (!bit) break;
    motion_mode++;
  }
  unsigned filter = d->inter->filter_index;
  if (d->inter->filter_switchable) {
    unsigned af = avail_u ? d->filters[(r - 1) & 15][c] : 3;
    unsigned lf = avail_l ? d->filters[r & 15][c - 1] : 3;
    unsigned fc = af == lf ? af : af == 3 ? lf : lf == 3 ? af : 3;
    static const uint8_t fp[4][2] = {{235,162},{36,255},{34,3},{149,144}};
    if (read_branch(d, fp[fc][0], BR(d, filter[fc][0]), &bit)) return -1;
    filter = 0;
    if (bit) {
      if (read_branch(d, fp[fc][1], BR(d, filter[fc][1]), &bit)) return -1;
      filter = 1 + bit;
    }
  }
  unsigned vector_count=current.b==3?1:2;
  if(motion_mode==1 || motion_mode==2)
    for(unsigned i=0;i<vector_count;i++)vectors[i]=choices[i][motion_mode-1];
  if (motion_mode == 3) {
    struct hvr_vp9_noncoef_model fallback;
    struct hvr_vp9_noncoef_model *probs=d->noncoef;
    if (!probs) {hvr_vp9_noncoef_init(&fallback);probs=&fallback;}
    for(unsigned i=0;i<vector_count;i++) {
      int row,col,ar=choices[i][0].row,ac=choices[i][0].col;
      int hp=d->inter->high_precision_mv && (ar<0?-ar:ar)<64 && (ac<0?-ac:ac)<64;
      if(hvr_vp9_mv_difference(&d->b,probs,hp,&row,&col))return -1;
      vectors[i].row=ar+row;vectors[i].col=ac+col;
      if(!d->motion && (vectors[i].row||vectors[i].col))return fail(d,11,r,c,((unsigned)(row&0xffff)<<16)|(unsigned)(col&0xffff));
    }
  }
  TRACE("inter x=%u y=%u %ux%u skip=%u tx=%u ref=%u/%u mode=%u bit=%zu\n",c*8,r*8,bw,bh,skip,tx,current.a,current.b,motion_mode,d->b.bit);
  d->result->reason = 33;
  unsigned eob_total=0;
  for (unsigned plane = 0; plane < 3; plane++) {
    unsigned sub = plane != 0, px = (c * 8) >> sub, py = (r * 8) >> sub,
             pw = bw >> sub, ph = bh >> sub;
    unsigned ptx = min_u(tx, log2u(min_u(pw, ph)) - 2), side = 4u << ptx,
             step = 1u << ptx;
    unsigned maxx = (d->miw * 8) >> sub, maxy = (d->mih * 8) >> sub;
    unsigned fw = (h->frame.width + sub) >> sub, fh = (h->frame.height + sub) >> sub;
    size_t st = d->stride[plane];

    /* Hoisted whole-block (pw x ph) inter prediction!
     * Eliminates 4x-64x redundant per-transform-block subpel calls AND zero-MV copies! */
    int whole_predicted = 0;
    if (px + pw <= maxx && py + ph <= maxy && px + pw <= fw && py + ph <= fh) {
      uint8_t *dp = d->p[plane] + (size_t)py * st + px;
      if (vector_count == 1) {
        unsigned rf = current.a;
        if (vectors[0].row == 0 && vectors[0].col == 0) {
          const uint8_t *sp = d->ref[rf][plane] + (size_t)py * st + px;
#ifdef __KNC__
          if (pw == 64 && (((uintptr_t)sp & 63u) == 0) && (((uintptr_t)dp & 63u) == 0)) {
            for (unsigned y = 0; y < ph; y++) {
              _mm512_store_epi32(dp + (size_t)y * st, _mm512_load_epi32(sp + (size_t)y * st));
            }
          } else
#endif
          if ((pw & 7u) == 0) {
            unsigned qw = pw >> 3;
            for (unsigned y = 0; y < ph; y++) {
              const uint8_t *sr = sp + (size_t)y * st;
              uint8_t *dr = dp + (size_t)y * st;
              for (unsigned q = 0; q < qw; q++) {
                uint64_t v; __builtin_memcpy(&v, sr + (size_t)q * 8u, 8);
                __builtin_memcpy(dr + (size_t)q * 8u, &v, 8);
              }
            }
          } else {
            for (unsigned y = 0; y < ph; y++) {
              uint32_t v; __builtin_memcpy(&v, sp + (size_t)y * st, 4);
              __builtin_memcpy(dp + (size_t)y * st, &v, 4);
            }
          }
        } else {
          int sy_mv = clamp_int((2 * vectors[0].row) >> sub,
            -((int)r * 8 * 16 >> sub) - ((4 + (int)(bh >> sub)) * 16),
            (((int)d->mih - (int)(bh / 8) - (int)r) * 8 * 16 >> sub) + ((4 + (int)(bh >> sub)) * 16 - 16));
          int sx_mv = clamp_int((2 * vectors[0].col) >> sub,
            -((int)c * 8 * 16 >> sub) - ((4 + (int)(bw >> sub)) * 16),
            (((int)d->miw - (int)(bw / 8) - (int)c) * 8 * 16 >> sub) + ((4 + (int)(bw >> sub)) * 16 - 16));
          int mr = sub ? sy_mv : sy_mv / 2, mc = sub ? sx_mv : sx_mv / 2;
          if (hvr_vp9_inter_predict(dp, st, d->ref[rf][plane], st, fw, fh, px, py, pw, ph, mr, mc, sub, filter))
            return -1;
        }
      } else {
        uint8_t pred_buf[2][4160] __attribute__((aligned(64))); /* 64x64 + 64B tail for KNC vloadunpackhd */
        const uint8_t *psrc[2];
        size_t pstr[2];
        for (unsigned list = 0; list < 2; list++) {
          unsigned rf = list ? current.b : current.a;
          if (vectors[list].row == 0 && vectors[list].col == 0) {
            /* Zero-copy direct reference pointer! */
            psrc[list] = d->ref[rf][plane] + (size_t)py * st + px;
            pstr[list] = st;
          } else {
            int sy_mv = clamp_int((2 * vectors[list].row) >> sub,
              -((int)r * 8 * 16 >> sub) - ((4 + (int)(bh >> sub)) * 16),
              (((int)d->mih - (int)(bh / 8) - (int)r) * 8 * 16 >> sub) + ((4 + (int)(bh >> sub)) * 16 - 16));
            int sx_mv = clamp_int((2 * vectors[list].col) >> sub,
              -((int)c * 8 * 16 >> sub) - ((4 + (int)(bw >> sub)) * 16),
              (((int)d->miw - (int)(bw / 8) - (int)c) * 8 * 16 >> sub) + ((4 + (int)(bw >> sub)) * 16 - 16));
            int mr = sub ? sy_mv : sy_mv / 2, mc = sub ? sx_mv : sx_mv / 2;
            if (hvr_vp9_inter_predict(pred_buf[list], 64, d->ref[rf][plane], st, fw, fh, px, py, pw, ph, mr, mc, sub, filter))
              return -1;
            psrc[list] = pred_buf[list];
            pstr[list] = 64;
          }
        }
#ifdef __KNC__
        mvex_vp9_avg_pred(dp, st, psrc[0], pstr[0], psrc[1], pstr[1], pw, ph);
#else
        for (unsigned y = 0; y < ph; y++)
          for (unsigned x = 0; x < pw; x++)
            dp[(size_t)y * st + x] = (uint8_t)((psrc[0][(size_t)y * pstr[0] + x] + psrc[1][(size_t)y * pstr[1] + x] + 1) >> 1);
#endif
      }
      whole_predicted = 1;
      if (skip) {
        for (unsigned sx = 0; sx < pw; sx += 4)
          if ((px + sx) / 4 < NZ_MAX) d->anz[plane][(px + sx) / 4] = 0;
        for (unsigned sy = 0; sy < ph; sy += 4)
          d->lnz[plane][((py + sy) / 4) & 15] = 0;
        continue;
      }
    }

    for (unsigned sy = 0; sy < ph; sy += side)
      for (unsigned sx = 0; sx < pw; sx += side) {
        unsigned xx = px + sx, yy = py + sy, eob = 0;
        if (xx < maxx && yy < maxy) {
          if (!whole_predicted) {
            if (vector_count == 1) {
              unsigned rf = current.a;
              uint8_t *dp = d->p[plane] + (size_t)yy * st + xx;
              if (vectors[0].row == 0 && vectors[0].col == 0) {
                const uint8_t *sp = d->ref[rf][plane] + (size_t)yy * st + xx;
                for (unsigned y = 0; y < side; y++)
                  for (unsigned x = 0; x < side; x++) dp[(size_t)y * st + x] = sp[(size_t)y * st + x];
              } else {
                int sy_mv = clamp_int((2 * vectors[0].row) >> sub,
                  -((int)r * 8 * 16 >> sub) - ((4 + (int)(bh >> sub)) * 16),
                  (((int)d->mih - (int)(bh / 8) - (int)r) * 8 * 16 >> sub) + ((4 + (int)(bh >> sub)) * 16 - 16));
                int sx_mv = clamp_int((2 * vectors[0].col) >> sub,
                  -((int)c * 8 * 16 >> sub) - ((4 + (int)(bw >> sub)) * 16),
                  (((int)d->miw - (int)(bw / 8) - (int)c) * 8 * 16 >> sub) + ((4 + (int)(bw >> sub)) * 16 - 16));
                int mr = sub ? sy_mv : sy_mv / 2, mc = sub ? sx_mv : sx_mv / 2;
                if (hvr_vp9_inter_predict(dp, st, d->ref[rf][plane], st, fw, fh, xx, yy, side, side, mr, mc, sub, filter))
                  return -1;
              }
            } else {
              uint8_t pred[2][1088] __attribute__((aligned(64)));
              for (unsigned list = 0; list < 2; list++) {
                unsigned rf = list ? current.b : current.a;
                if (vectors[list].row == 0 && vectors[list].col == 0) {
                  const uint8_t *sp = d->ref[rf][plane] + (size_t)yy * st + xx;
                  for (unsigned y = 0; y < side; y++)
                    for (unsigned x = 0; x < side; x++) pred[list][y * side + x] = sp[(size_t)y * st + x];
                  continue;
                }
                int sy_mv = clamp_int((2 * vectors[list].row) >> sub,
                  -((int)r * 8 * 16 >> sub) - ((4 + (int)(bh >> sub)) * 16),
                  (((int)d->mih - (int)(bh / 8) - (int)r) * 8 * 16 >> sub) + ((4 + (int)(bh >> sub)) * 16 - 16));
                int sx_mv = clamp_int((2 * vectors[list].col) >> sub,
                  -((int)c * 8 * 16 >> sub) - ((4 + (int)(bw >> sub)) * 16),
                  (((int)d->miw - (int)(bw / 8) - (int)c) * 8 * 16 >> sub) + ((4 + (int)(bw >> sub)) * 16 - 16));
                int mr = sub ? sy_mv : sy_mv / 2, mc = sub ? sx_mv : sx_mv / 2;
                if (hvr_vp9_inter_predict(pred[list], side, d->ref[rf][plane], st, fw, fh, xx, yy, side, side, mr, mc, sub, filter))
                  return -1;
              }
              for (unsigned y = 0; y < side; y++)
                for (unsigned x = 0; x < side; x++)
                  d->p[plane][(size_t)(yy + y) * st + xx + x] = (uint8_t)((pred[0][y * side + x] + pred[1][y * side + x] + 1) >> 1);
            }
          }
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
            size_t before_bit = d->b.bit;
            int coeff_rc = hvr_vp9_coefficients(&d->b, ptx, sub, 1, a + l, coeff, &eob, d->model);
            TRACE("  residual plane=%u x=%u y=%u tx=%u ctx=%u eob=%u bits=%zu..%zu rc=%d\n", plane, xx, yy, ptx, a + l, eob, before_bit, d->b.bit, coeff_rc);
#ifndef HVR_TRACE
            (void)before_bit;
#endif
            if (coeff_rc) {
              d->result->detail = (unsigned)(-coeff_rc) * 1000000u + ptx * 100000u + sub * 10000u + (a + l) * 1000u + (unsigned)(d->b.bit / 8);
              return -1;
            }
            if (eob != 0) {
              eob_total++;
              int dc = qclip((int)h->base_qindex + (sub ? h->uv_dc_delta : h->y_dc_delta)),
                  ac = qclip((int)h->base_qindex + (sub ? h->uv_ac_delta : 0));
              if (eob == 1) {
                int32_t dq = coeff[0] * hvr_dc_qlookup[dc];
                if (ptx == 3) dq /= 2;
                if (dq < -32768 || dq > 32767) return -1;
                int32_t t1 = (int32_t)(((int64_t)dq * 11585 + 8192) >> 14);
                int32_t t2 = (int32_t)(((int64_t)t1 * 11585 + 8192) >> 14);
                unsigned sh = (ptx == 0) ? 4U : (ptx == 1) ? 5U : 6U;
                int32_t dc_res = (t2 + (1 << (sh - 1))) >> sh;
                if (dc_res != 0) {
                  uint8_t *dp = d->p[plane] + (size_t)yy * st + xx;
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
                if (hvr_vp9_inverse_dct(coeff, residual, side))
                  return -1;
                uint8_t *dp = d->p[plane] + (size_t)yy * st + xx;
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
  /* VP9 stores an inter block as skipped for later contexts and loop
   * filtering when every coded transform has an empty coefficient stream. */
  if(!eob_total)skip=1;
  for (unsigned x = 0; x < bw / 8 && c + x < d->miw; x++) {
    d->askip[c + x] = (uint8_t)skip;
    d->atx[c + x] = (uint8_t)tx;
  }
  for (unsigned y = 0; y < bh / 8 && r + y < d->mih; y++) {
    unsigned j = (r + y) & 7;
    d->lskip[j] = (uint8_t)skip;
    d->ltx[j] = (uint8_t)tx;
  }
  for (unsigned y = 0; y < bh / 8 && r + y < d->mih; y++)
    for (unsigned x = 0; x < bw / 8 && c + x < d->miw; x++) {
      d->known[(r + y) & 15][c + x] = 1;
      d->filters[(r + y) & 15][c + x] = (uint8_t)filter;
      d->refs_a[(r + y) & 15][c + x] = (uint8_t)current.a;
      d->refs_b[(r + y) & 15][c + x] = (uint8_t)current.b;
      d->motion_modes[(r + y) & 15][c + x] = (uint8_t)motion_mode;
      if(d->motion){struct hvr_vp9_motion_cell *cell=&d->motion->cells[(size_t)(r+y)*d->motion->width+c+x];
        cell->valid=1;cell->mode=(uint8_t)motion_mode;cell->ref[0]=current.a;cell->ref[1]=current.b;
        cell->block_width=bw;cell->block_height=bh;cell->tx_size=tx;cell->skip=skip;
        for(unsigned i=0;i<2;i++){cell->row[i]=(int16_t)vectors[i].row;cell->col[i]=(int16_t)vectors[i].col;}}
    }
  d->result->blocks++;
  return 0;
}
static int read_inter_partition(struct decoder *d, unsigned log, int above,
                                int left, int rows, int cols,
                                enum hvr_partition *out) {
  unsigned ctx=(log-3)*4+(left?2:0)+(above?1:0), bit;
  if (!rows && !cols) *out=HVR_PART_SPLIT;
  else if (!rows) {
    unsigned p=d->noncoef?d->noncoef->partition[ctx][1].p:hvr_default_partition_probs[ctx*3+1];
    if(hvr_vp9_bool_read(&d->b,p,&bit))return -1;
    *out=bit?HVR_PART_SPLIT:HVR_PART_HORZ;
  } else if (!cols) {
    unsigned p=d->noncoef?d->noncoef->partition[ctx][2].p:hvr_default_partition_probs[ctx*3+2];
    if(hvr_vp9_bool_read(&d->b,p,&bit))return -1;
    *out=bit?HVR_PART_SPLIT:HVR_PART_VERT;
  } else {
    unsigned p=d->noncoef?d->noncoef->partition[ctx][0].p:hvr_default_partition_probs[ctx*3];
    if(hvr_vp9_bool_read(&d->b,p,&bit))return -1;
    if(!bit) *out=HVR_PART_NONE;
    else {
      p=d->noncoef?d->noncoef->partition[ctx][1].p:hvr_default_partition_probs[ctx*3+1];
      if(hvr_vp9_bool_read(&d->b,p,&bit))return -1;
      if(!bit) *out=HVR_PART_HORZ;
      else {
        p=d->noncoef?d->noncoef->partition[ctx][2].p:hvr_default_partition_probs[ctx*3+2];
        if(hvr_vp9_bool_read(&d->b,p,&bit))return -1;
        *out=bit?HVR_PART_SPLIT:HVR_PART_VERT;
      }
    }
  }
  if(d->noncoef)d->noncoef->partition_symbols[ctx][*out]++;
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
  if (read_inter_partition(d, log, !!(above & bit), !!(left & bit), rows,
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
int hvr_vp9_intertile_model(const uint8_t *data, size_t size,
                    const struct hvr_vp9_inter_header *h, unsigned tx_mode,
                    unsigned x0, unsigned x1, uint8_t *planes[3],
                    const uint8_t *references[3][3], const size_t strides[3],
                    struct hvr_intertile_result *result,
                    struct hvr_vp9_coeff_model *model,
                    struct hvr_vp9_noncoef_model *noncoef, unsigned reference_mode,
                    struct hvr_vp9_motion_grid *current_motion,
                    const struct hvr_vp9_motion_grid *previous_motion) {
  if (!result)
    return -1;
  memset(result, 0, sizeof *result);
  if (!data || !h || !planes || !references || !strides || !planes[0] ||
      !planes[1] || !planes[2] || h->common.frame.profile != 0 || h->common.segmentation_enabled ||
      !h->common.frame.width || !h->common.frame.height || h->common.frame.width > 4096 ||
      h->common.frame.height > 4096 || x0 >= x1 || x1 > h->common.frame.width || (x0 % 64) ||
      (x1 % 64) || tx_mode > 4 || (reference_mode != 0 && reference_mode != 2) || strides[0] < ((h->common.frame.width + 63) & ~63u) ||
      strides[1] < (((h->common.frame.width + 63) & ~63u) / 2) ||
      strides[2] < (((h->common.frame.width + 63) & ~63u) / 2))
    return -1;
  struct decoder d;
  memset(&d, 0, sizeof d);
  d.h = &h->common;
  d.inter = h;
  d.miw = (h->common.frame.width + 7) / 8;
  d.mih = (h->common.frame.height + 7) / 8;
  if((current_motion && (!current_motion->cells || current_motion->width!=d.miw || current_motion->height!=d.mih)) ||
     (previous_motion && (!previous_motion->cells || previous_motion->width!=d.miw || previous_motion->height!=d.mih)))return -1;
  d.motion=current_motion;d.previous=previous_motion;
  d.tile_start = x0 / 8;
  d.tile_end = x1 / 8;
  d.tx_mode = tx_mode;
  d.reference_mode = reference_mode;
  d.result = result;
  d.model = model;
  d.noncoef = noncoef;
  for (unsigned i = 0; i < 3; i++) {
    d.p[i] = planes[i];
    for (unsigned j=0;j<3;j++) d.ref[j][i] = references[j][i];
    d.stride[i] = strides[i];
  }
  result->reason = 10;
  if (hvr_vp9_bool_init(&d.b, data, size))
    return -1;
  for (unsigned r = 0; r < d.mih; r += 8) {
    for (unsigned i = 0; i < 8; i++)
      memset(d.known[(r + i) & 15], 0, sizeof d.known[0]);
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
  result->detail = (unsigned)((d.b.bit + 7) / 8);
  return 0;
}
int hvr_vp9_intertile(const uint8_t *data, size_t size,
                    const struct hvr_vp9_inter_header *h, unsigned tx_mode,
                    unsigned x0, unsigned x1, uint8_t *planes[3],
                    const uint8_t *reference[3], const size_t strides[3],
                    struct hvr_intertile_result *result) {
  const uint8_t *references[3][3] = {
    {reference[0],reference[1],reference[2]}, {0,0,0}, {0,0,0}
  };
  return hvr_vp9_intertile_model(data, size, h, tx_mode, x0, x1, planes,
                                references, strides, result, 0, 0, 0, 0, 0);
}
