#include "vp9_inter_predict.h"
#ifdef __KNC__
#include <immintrin.h>
extern void mvex_vp9_subpel_h(uint8_t *dst, size_t ds, const uint8_t *ref_m3, size_t rs,
                              uint32_t w, uint32_t h, const int32_t *taps8);
extern void mvex_vp9_subpel_v(uint8_t *dst, size_t ds, const uint8_t *ref_m3row, size_t rs,
                              uint32_t w, uint32_t h, const int32_t *taps8);
extern void mvex_vp9_subpel_hv(uint8_t *dst, size_t ds, const uint8_t *ref_m3m3, size_t rs,
                               uint32_t w, uint32_t h, const int32_t *taps_h, const int32_t *taps_v);
#endif
static inline int clampi(int a,int lo,int hi){return a<lo?lo:a>hi?hi:a;}
static inline uint8_t clip(int v){return (uint8_t)clampi(v,0,255);}
int hvr_vp9_inter_predict(uint8_t *dst,size_t ds,const uint8_t *ref,size_t rs,
 unsigned fw,unsigned fh,unsigned x,unsigned y,unsigned w,unsigned h,
 int mr,int mc,unsigned sub,unsigned filter){
 if(!dst||!ref||!fw||!fh||fw>16384||fh>16384||rs<fw||!w||!h||w>64||h>64||ds<w||
    x>=fw||y>=fh||sub>1||filter>3||mr< -32768||mr>32767||mc< -32768||mc>32767)return -1;
 int dx=sub?mc:2*mc,dy=sub?mr:2*mr;
 int sx=(int)x*16+dx,sy=(int)y*16+dy;
 int ix=sx>>4,iy=sy>>4,fx=sx&15,fy=sy&15;
 /* The zero-phase VP9 filter is an identity. Fast-copy interior blocks in
  * 64-bit / 512-bit chunks instead of byte-by-byte clampi() loops! */
 if(!fx&&!fy){
  if(ix>=0&&iy>=0&&(unsigned)(ix+(int)w)<=fw&&(unsigned)(iy+(int)h)<=fh){
   const uint8_t *sp=ref+(size_t)iy*rs+(size_t)ix;
   uint8_t *dp=dst;
   if(w==64&&(((uintptr_t)sp&63u)==0)&&(((uintptr_t)dp&63u)==0)){
#ifdef __KNC__
    for(unsigned r=0;r<h;r++){
     _mm512_store_epi32(dp+(size_t)r*ds,_mm512_load_epi32(sp+(size_t)r*rs));
    }
    return 0;
#endif
   }
   if((w&7u)==0){
    unsigned qw=w>>3;
    for(unsigned r=0;r<h;r++){
     const uint8_t *sr=sp+(size_t)r*rs;
     uint8_t *dr=dp+(size_t)r*ds;
     for(unsigned c=0;c<qw;c++){
      uint64_t v; __builtin_memcpy(&v,sr+(size_t)c*8u,8);
      __builtin_memcpy(dr+(size_t)c*8u,&v,8);
     }
    }
    return 0;
   }
   if(w==4){
    for(unsigned r=0;r<h;r++){
     uint32_t v; __builtin_memcpy(&v,sp+(size_t)r*rs,4);
     __builtin_memcpy(dp+(size_t)r*ds,&v,4);
    }
    return 0;
   }
   for(unsigned r=0;r<h;r++)for(unsigned c=0;c<w;c++)dp[(size_t)r*ds+c]=sp[(size_t)r*rs+c];
   return 0;
  }
  for(unsigned r=0;r<h;r++){
   const uint8_t *sr=ref+(size_t)clampi(iy+(int)r,0,(int)fh-1)*rs;
   uint8_t *dr=dst+(size_t)r*ds;
   for(unsigned c=0;c<w;c++)dr[c]=sr[clampi(ix+(int)c,0,(int)fw-1)];
  }
  return 0;
 }
#ifdef __KNC__
 /* Pure 512-bit KNC MVEX-ASM fast paths for ALL VP9 sizes w in {4,8,16,32,64}, h mult of 4! */
 if((w==4||w==8||w==16||w==32||w==64)&&(h>=4&&!(h&3u))){
  int h_ok = (ix>=3) && (ix+(int)w+4<=(int)fw);
  int v_ok = (iy>=3) && (iy+(int)h+4<=(int)fh);
  /* Ensure unaligned 16B/32B loads never read past the last allocated frame row */
  int safe_tail = (iy+(int)h<(int)fh) || (ix+(int)w+29<=(int)rs);
  if(!fy && h_ok && iy>=0 && iy+(int)h<=(int)fh && safe_tail){
   mvex_vp9_subpel_h(dst,ds,ref+(size_t)iy*rs+(size_t)(ix-3),rs,w,h,hvr_vp9_subpel_i32[filter][fx]);
   return 0;
  }
  if(!fx && v_ok && ix>=0 && ix+(int)w<=(int)fw && safe_tail){
   mvex_vp9_subpel_v(dst,ds,ref+(size_t)(iy-3)*rs+(size_t)ix,rs,w,h,hvr_vp9_subpel_i32[filter][fy]);
   return 0;
  }
  if(fx && fy && h_ok && v_ok && safe_tail){
   mvex_vp9_subpel_hv(dst,ds,ref+(size_t)(iy-3)*rs+(size_t)(ix-3),rs,w,h,hvr_vp9_subpel_i32[filter][fx],hvr_vp9_subpel_i32[filter][fy]);
   return 0;
  }

  /* Edge-emulated border tile (<= 71 x 71 in L1 stack) -> dispatch straight into 512-bit MVEX-ASM! */
  uint8_t emu[72 * 80 + 64] __attribute__((aligned(64)));
  int x_start = fx ? (ix - 3) : ix;
  int y_start = fy ? (iy - 3) : iy;
  unsigned ew = fx ? (w + 7U) : w;
  unsigned eh = fy ? (h + 7U) : h;
  int x_in_ok = (x_start >= 0 && x_start + (int)ew <= (int)fw);
  for(unsigned r = 0; r < eh; r++){
   int yy = clampi(y_start + (int)r, 0, (int)fh - 1);
   const uint8_t *sr = ref + (size_t)yy * rs;
   uint8_t *dr = emu + (size_t)r * 80U;
   if(x_in_ok){
    __builtin_memcpy(dr, sr + x_start, ew);
   } else {
    int c = 0;
    int x0 = x_start;
    if(x0 < 0){
     int cnt = -x0;
     if(cnt > (int)ew) cnt = (int)ew;
     uint8_t lv = sr[0];
     for(int k = 0; k < cnt; k++) dr[k] = lv;
     c = cnt;
    }
    int mid_end = (int)fw - x0;
    if(mid_end > (int)ew) mid_end = (int)ew;
    if(c < mid_end){
     __builtin_memcpy(dr + c, sr + x0 + c, (size_t)(mid_end - c));
     c = mid_end;
    }
    if(c < (int)ew){
     uint8_t rv = sr[fw - 1U];
     for(; c < (int)ew; c++) dr[c] = rv;
    }
   }
  }
  if(!fy){
   mvex_vp9_subpel_h(dst,ds,emu,80U,w,h,hvr_vp9_subpel_i32[filter][fx]);
  } else if(!fx){
   mvex_vp9_subpel_v(dst,ds,emu,80U,w,h,hvr_vp9_subpel_i32[filter][fy]);
  } else {
   mvex_vp9_subpel_hv(dst,ds,emu,80U,w,h,hvr_vp9_subpel_i32[filter][fx],hvr_vp9_subpel_i32[filter][fy]);
  }
  return 0;
 }
#endif
 if(!fy){
  const int16_t *fh_t=hvr_vp9_subpel[filter][fx];
  for(unsigned r=0;r<h;r++){
   const uint8_t *sr=ref+(size_t)clampi(iy+(int)r,0,(int)fh-1)*rs;
   uint8_t *dr=dst+(size_t)r*ds;
   for(unsigned c=0;c<w;c++){
    int sum=64;
    for(int k=0;k<8;k++)sum+=fh_t[k]*sr[clampi(ix+(int)c+k-3,0,(int)fw-1)];
    dr[c]=clip(sum>>7);
   }
  }
  return 0;
 }
 if(!fx){
  const int16_t *fv_t=hvr_vp9_subpel[filter][fy];
  for(unsigned r=0;r<h;r++){
   uint8_t *dr=dst+(size_t)r*ds;
   for(unsigned c=0;c<w;c++){
    int xx=clampi(ix+(int)c,0,(int)fw-1),sum=64;
    for(int k=0;k<8;k++)sum+=fv_t[k]*ref[(size_t)clampi(iy+(int)r+k-3,0,(int)fh-1)*rs+xx];
    dr[c]=clip(sum>>7);
   }
  }
  return 0;
 }
 /* Boundary fallback for blocks touching frame edges */
 uint8_t tmp[71][64];
 const int16_t *fh_t=hvr_vp9_subpel[filter][fx];
 const int16_t *fv_t=hvr_vp9_subpel[filter][fy];
 for(unsigned r=0;r<h+7;r++){
  const uint8_t *sr=ref+(size_t)clampi(iy+(int)r-3,0,(int)fh-1)*rs;
  for(unsigned c=0;c<w;c++){
   int sum=64;
   for(int k=0;k<8;k++)sum+=fh_t[k]*sr[clampi(ix+(int)c+k-3,0,(int)fw-1)];
   tmp[r][c]=clip(sum>>7);
  }
 }
 for(unsigned r=0;r<h;r++){
  uint8_t *dr=dst+(size_t)r*ds;
  for(unsigned c=0;c<w;c++){
   int sum=64;
   for(unsigned k=0;k<8;k++)sum+=fv_t[k]*tmp[r+k][c];
   dr[c]=clip(sum>>7);
  }
 }
 return 0;
}
