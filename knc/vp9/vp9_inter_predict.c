#include "vp9_inter_predict.h"
#ifdef __KNC__
#include <immintrin.h>
#endif
static int clampi(int a,int lo,int hi){return a<lo?lo:a>hi?hi:a;}
static int floor_div(int a,int b){int q=a/b,r=a%b;return q-(r<0);}
static uint8_t clip(int v){return (uint8_t)clampi(v,0,255);}
#ifdef __KNC__
/* Separable VP9 interpolation across sixteen output samples. Gathering bytes
 * into aligned dword lanes handles arbitrary strides and frame boundaries. */
static void mvex_predict(uint8_t *dst,size_t ds,const uint8_t *ref,size_t rs,
 unsigned fw,unsigned fh,unsigned w,unsigned h,int ix,int iy,int fx,int fy,unsigned filter){
 int32_t tmp[71][64] __attribute__((aligned(64)));
 int32_t lanes[16] __attribute__((aligned(64)));
 __m512i zero=_mm512_set1_epi32(0),max=_mm512_set1_epi32(255);
 for(unsigned r=0;r<h+7;r++)for(unsigned c=0;c<w;c+=16){
  int yy=clampi(iy+(int)r-3,0,(int)fh-1);
  __m512i sum=_mm512_set1_epi32(64);
  for(int k=0;k<8;k++){
   int coefficient=hvr_vp9_subpel[filter][fx][k];if(!coefficient)continue;
   for(unsigned i=0;i<16;i++)lanes[i]=ref[(size_t)yy*rs+clampi(ix+(int)c+(int)i+k-3,0,(int)fw-1)];
   sum=_mm512_add_epi32(sum,_mm512_mullo_epi32(_mm512_load_epi32(lanes),_mm512_set1_epi32(coefficient)));
  }
  sum=_mm512_min_epi32(_mm512_max_epi32(_mm512_srai_epi32(sum,7),zero),max);
  _mm512_store_epi32(&tmp[r][c],sum);
 }
 for(unsigned r=0;r<h;r++)for(unsigned c=0;c<w;c+=16){
  __m512i sum=_mm512_set1_epi32(64);
  for(unsigned k=0;k<8;k++){
   int coefficient=hvr_vp9_subpel[filter][fy][k];if(!coefficient)continue;
   sum=_mm512_add_epi32(sum,_mm512_mullo_epi32(_mm512_load_epi32(&tmp[r+k][c]),_mm512_set1_epi32(coefficient)));
  }
  sum=_mm512_min_epi32(_mm512_max_epi32(_mm512_srai_epi32(sum,7),zero),max);_mm512_store_epi32(lanes,sum);
  for(unsigned i=0;i<16;i++)dst[(size_t)r*ds+c+i]=(uint8_t)lanes[i];
 }
}
#endif
int hvr_vp9_inter_predict(uint8_t *dst,size_t ds,const uint8_t *ref,size_t rs,
 unsigned fw,unsigned fh,unsigned x,unsigned y,unsigned w,unsigned h,
 int mr,int mc,unsigned sub,unsigned filter){
 if(!dst||!ref||!fw||!fh||fw>16384||fh>16384||rs<fw||!w||!h||w>64||h>64||ds<w||
    x>=fw||y>=fh||sub>1||filter>3||mr< -32768||mr>32767||mc< -32768||mc>32767)return -1;
 int dx=sub?mc:2*mc,dy=sub?mr:2*mr;
 int sx=(int)x*16+dx,sy=(int)y*16+dy;
 int ix=floor_div(sx,16),iy=floor_div(sy,16),fx=sx-ix*16,fy=sy-iy*16;
#ifdef __KNC__
 if(w>=16&&!(w&15)&&(fx||fy)){mvex_predict(dst,ds,ref,rs,fw,fh,w,h,ix,iy,fx,fy,filter);return 0;}
#endif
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
 if(!fy){
  for(unsigned r=0;r<h;r++)for(unsigned c=0;c<w;c++){
   int yy=clampi(iy+(int)r,0,(int)fh-1),sum=0;
   for(int k=0;k<8;k++)sum+=hvr_vp9_subpel[filter][fx][k]*ref[(size_t)yy*rs+clampi(ix+(int)c+k-3,0,(int)fw-1)];
   dst[(size_t)r*ds+c]=clip(floor_div(sum+64,128));
  }
  return 0;
 }
 if(!fx){
  for(unsigned r=0;r<h;r++)for(unsigned c=0;c<w;c++){
   int xx=clampi(ix+(int)c,0,(int)fw-1),sum=0;
   for(int k=0;k<8;k++)sum+=hvr_vp9_subpel[filter][fy][k]*ref[(size_t)clampi(iy+(int)r+k-3,0,(int)fh-1)*rs+xx];
   dst[(size_t)r*ds+c]=clip(floor_div(sum+64,128));
  }
  return 0;
 }
 /* Each intermediate row feeds up to eight output rows. Compute it once,
  * keeping VP9's required clipping between the two filter passes. */
 uint8_t tmp[71][64];
 for(unsigned r=0;r<h+7;r++)for(unsigned c=0;c<w;c++){
  int yy=clampi(iy+(int)r-3,0,(int)fh-1),sum=0;
  for(int k=0;k<8;k++)sum+=hvr_vp9_subpel[filter][fx][k]*ref[(size_t)yy*rs+clampi(ix+(int)c+k-3,0,(int)fw-1)];
  tmp[r][c]=clip(floor_div(sum+64,128));
 }
 for(unsigned r=0;r<h;r++)for(unsigned c=0;c<w;c++){
  int sum=0;for(unsigned k=0;k<8;k++)sum+=hvr_vp9_subpel[filter][fy][k]*tmp[r+k][c];
  dst[(size_t)r*ds+c]=clip(floor_div(sum+64,128));
 }
 return 0;
}
