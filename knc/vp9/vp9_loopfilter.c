#include "vp9_loopfilter.h"
#include <stdlib.h>
#ifdef __KNC__
#include <immintrin.h>
#endif
void hvr_vp9_loop_reset(struct hvr_vp9_loop_state *s){s->ref_delta[0]=1;s->ref_delta[1]=0;s->ref_delta[2]=-1;s->ref_delta[3]=-1;s->mode_delta[0]=s->mode_delta[1]=0;}
void hvr_vp9_loop_update(struct hvr_vp9_loop_state *s,const struct hvr_vp9_key_header *h){
 for(unsigned i=0;i<6;i++)if(h->loop_delta_mask&(1u<<i)){if(i<4)s->ref_delta[i]=h->loop_deltas[i];else s->mode_delta[i-4]=h->loop_deltas[i];}
}
static int clamp(int v,int lo,int hi){return v<lo?lo:v>hi?hi:v;}
static int absi(int a){return a<0?-a:a;}
static int divfloor(int a,int b){int q=a/b,r=a%b;return q-(r<0);}
static int readp(const uint8_t *p,size_t stride,int x,int y,int dx,int dy,int i,int w,int h){
 int xx=clamp(x+i*dx,0,w-1),yy=clamp(y+i*dy,0,h-1);return p[(size_t)yy*stride+xx];
}
static void writep(uint8_t *p,size_t stride,int x,int y,int dx,int dy,int i,int w,int h,int value){
 int xx=x+i*dx,yy=y+i*dy;if(xx>=0&&xx<w&&yy>=0&&yy<h)p[(size_t)yy*stride+xx]=(uint8_t)value;
}
static void sample(uint8_t *p,size_t stride,int x,int y,int dx,int dy,int w,int h,unsigned size,int limit,int blimit,int thresh,int32_t values[10][16],unsigned lane){
 int a[8],b[8];for(int i=0;i<4;i++){a[i]=values[i][lane];b[i]=values[4+i][lane];}
 if(size==2)for(int i=4;i<8;i++){a[i]=readp(p,stride,x,y,dx,dy,-1-i,w,h);b[i]=readp(p,stride,x,y,dx,dy,i,w,h);}
 int same=1;unsigned check=size==2?8:4;
 for(unsigned i=0;i<check;i++)if(a[i]!=a[0]||b[i]!=a[0]){same=0;break;}
 if(same)return;
 int hev=absi(a[1]-a[0])>thresh||absi(b[1]-b[0])>thresh;
 for(int i=1;i<4;i++)if(absi(a[i]-a[i-1])>limit||absi(b[i]-b[i-1])>limit)return;
 if(2*absi(a[0]-b[0])+absi(a[1]-b[1])/2>blimit)return;
 int flat=1,flat2=1;for(int i=1;i<4;i++)if(absi(a[i]-a[0])>1||absi(b[i]-b[0])>1)flat=0;
 if(size==2)for(int i=4;i<8;i++)if(absi(a[i]-a[0])>1||absi(b[i]-b[0])>1)flat2=0;
 if(size==0||!flat){
  int filter=hev?clamp(a[1]-b[1],-128,127):0;
  filter=clamp(filter+3*(b[0]-a[0]),-128,127);
  int f1=divfloor(clamp(filter+4,-128,127),8),f2=divfloor(clamp(filter+3,-128,127),8);
  writep(p,stride,x,y,dx,dy,0,w,h,clamp(b[0]-128-f1,-128,127)+128);
  writep(p,stride,x,y,dx,dy,-1,w,h,clamp(a[0]-128+f2,-128,127)+128);
  if(!hev){int f=divfloor(f1+1,2);writep(p,stride,x,y,dx,dy,1,w,h,clamp(b[1]-128-f,-128,127)+128);writep(p,stride,x,y,dx,dy,-2,w,h,clamp(a[1]-128+f,-128,127)+128);}
 }else{
  int log=(size==1||!flat2)?3:4,n=(1<<(log-1))-1,result[14],samples[16];
  for(int i=-n-1;i<=n;i++)samples[i+n+1]=i<0?a[-i-1]:b[i];
  int sum=0;for(int j=-n;j<=n;j++)sum+=samples[clamp(-n+j,-n-1,n)+n+1];
  for(int i=-n;i<n;i++){
   result[i+n]=(sum+samples[i+n+1]+(1<<(log-1)))>>log;
   sum-=samples[clamp(i-n,-n-1,n)+n+1];
   sum+=samples[clamp(i+n+1,-n-1,n)+n+1];
  }
  for(int i=-n;i<n;i++)writep(p,stride,x,y,dx,dy,i,w,h,result[i+n]);
 }
}
struct filter_batch {
 int32_t values[10][16] __attribute__((aligned(64)));
 int x[16],y[16],size[16],limit[16],blimit[16],thresh[16];unsigned count;
};
/* The first eight rows contain p0..p3 and q0..q3. Rejecting edges uses
 * sixteen independent 32-bit lanes; actual filtering stays scalar until its
 * wider arithmetic has been independently validated on the card. */
static void flush_batch(struct filter_batch *batch,uint8_t *p,size_t stride,int dx,int dy,int w,int h){
 if(!batch->count)return;
 int32_t bad[16] __attribute__((aligned(64))),difference[16] __attribute__((aligned(64)));
#ifdef __KNC__
 for(unsigned row=0;row<10;row++)for(unsigned i=batch->count;i<16;i++)batch->values[row][i]=0;
 __m512i a[4],b[4];for(unsigned j=0;j<4;j++){a[j]=_mm512_load_epi32(batch->values[j]);b[j]=_mm512_load_epi32(batch->values[4+j]);}
 __m512i delta=_mm512_set1_epi32(0);
 for(unsigned j=1;j<4;j++){
  __m512i d=_mm512_sub_epi32(a[j],a[j-1]);d=_mm512_max_epi32(d,_mm512_sub_epi32(_mm512_set1_epi32(0),d));delta=_mm512_max_epi32(delta,d);
  d=_mm512_sub_epi32(b[j],b[j-1]);d=_mm512_max_epi32(d,_mm512_sub_epi32(_mm512_set1_epi32(0),d));delta=_mm512_max_epi32(delta,d);
 }
 __m512i d0=_mm512_sub_epi32(a[0],b[0]),d1=_mm512_sub_epi32(a[1],b[1]);
 d0=_mm512_max_epi32(d0,_mm512_sub_epi32(_mm512_set1_epi32(0),d0));d1=_mm512_max_epi32(d1,_mm512_sub_epi32(_mm512_set1_epi32(0),d1));
 __m512i cross=_mm512_add_epi32(_mm512_slli_epi32(d0,1),_mm512_srai_epi32(d1,1));
 __m512i over=_mm512_max_epi32(_mm512_sub_epi32(delta,_mm512_load_epi32(batch->values[8])),_mm512_sub_epi32(cross,_mm512_load_epi32(batch->values[9])));
 _mm512_store_epi32(bad,over);
 __m512i different=_mm512_set1_epi32(0);
 for(unsigned j=0;j<4;j++){
  __m512i d=_mm512_sub_epi32(a[j],a[0]);d=_mm512_max_epi32(d,_mm512_sub_epi32(_mm512_set1_epi32(0),d));different=_mm512_max_epi32(different,d);
  d=_mm512_sub_epi32(b[j],a[0]);d=_mm512_max_epi32(d,_mm512_sub_epi32(_mm512_set1_epi32(0),d));different=_mm512_max_epi32(different,d);
 }
 _mm512_store_epi32(difference,different);
 __m512i zero=_mm512_set1_epi32(0),flatdiff=zero;
 for(unsigned j=1;j<4;j++){
  __m512i d=_mm512_sub_epi32(a[j],a[0]);d=_mm512_max_epi32(d,_mm512_sub_epi32(zero,d));flatdiff=_mm512_max_epi32(flatdiff,d);
  d=_mm512_sub_epi32(b[j],b[0]);d=_mm512_max_epi32(d,_mm512_sub_epi32(zero,d));flatdiff=_mm512_max_epi32(flatdiff,d);
 }
 int32_t flatness[16] __attribute__((aligned(64)));_mm512_store_epi32(flatness,flatdiff);
 unsigned normal=0,hev=0;
 for(unsigned i=0;i<batch->count;i++)if(bad[i]<=0&&(difference[i]||batch->size[i]==2)){
  if(batch->size[i]==0||flatness[i]>1)normal|=1u<<i;
  if(absi(batch->values[1][i]-batch->values[0][i])>batch->thresh[i]||absi(batch->values[5][i]-batch->values[4][i])>batch->thresh[i])hev|=1u<<i;
 }
 if(normal){
  __m512i low=_mm512_set1_epi32(-128),high=_mm512_set1_epi32(127),z=_mm512_set1_epi32(0),mx=_mm512_set1_epi32(255);
  __m512i f=_mm512_mask_sub_epi32(z,(__mmask16)hev,a[1],b[1]);f=_mm512_min_epi32(_mm512_max_epi32(f,low),high);
  __m512i d=_mm512_sub_epi32(b[0],a[0]);f=_mm512_add_epi32(f,_mm512_add_epi32(d,_mm512_slli_epi32(d,1)));f=_mm512_min_epi32(_mm512_max_epi32(f,low),high);
  __m512i f1=_mm512_srai_epi32(_mm512_min_epi32(_mm512_max_epi32(_mm512_add_epi32(f,_mm512_set1_epi32(4)),low),high),3);
  __m512i f2=_mm512_srai_epi32(_mm512_min_epi32(_mm512_max_epi32(_mm512_add_epi32(f,_mm512_set1_epi32(3)),low),high),3);
  __m512i edge=_mm512_srai_epi32(_mm512_add_epi32(f1,_mm512_set1_epi32(1)),1);
  int32_t ao[16] __attribute__((aligned(64))),bo[16] __attribute__((aligned(64))),a1[16] __attribute__((aligned(64))),b1[16] __attribute__((aligned(64)));
  _mm512_store_epi32(ao,_mm512_min_epi32(_mm512_max_epi32(_mm512_add_epi32(a[0],f2),z),mx));
  _mm512_store_epi32(bo,_mm512_min_epi32(_mm512_max_epi32(_mm512_sub_epi32(b[0],f1),z),mx));
  _mm512_store_epi32(a1,_mm512_min_epi32(_mm512_max_epi32(_mm512_add_epi32(a[1],edge),z),mx));
  _mm512_store_epi32(b1,_mm512_min_epi32(_mm512_max_epi32(_mm512_sub_epi32(b[1],edge),z),mx));
  for(unsigned i=0;i<batch->count;i++)if(normal&(1u<<i)){
   writep(p,stride,batch->x[i],batch->y[i],dx,dy,0,w,h,bo[i]);writep(p,stride,batch->x[i],batch->y[i],dx,dy,-1,w,h,ao[i]);
   if(!(hev&(1u<<i))){writep(p,stride,batch->x[i],batch->y[i],dx,dy,1,w,h,b1[i]);writep(p,stride,batch->x[i],batch->y[i],dx,dy,-2,w,h,a1[i]);}
  }
 }
 for(unsigned i=0;i<batch->count;i++)if(!(normal&(1u<<i))&&bad[i]<=0&&(difference[i]||batch->size[i]==2))sample(p,stride,batch->x[i],batch->y[i],dx,dy,w,h,batch->size[i],batch->limit[i],batch->blimit[i],batch->thresh[i],batch->values,i);
#else
 for(unsigned i=0;i<batch->count;i++){
  int delta=0;for(unsigned j=1;j<4;j++){int a=absi(batch->values[j][i]-batch->values[j-1][i]),b=absi(batch->values[4+j][i]-batch->values[3+j][i]);if(a>delta)delta=a;if(b>delta)delta=b;}
  int cross=2*absi(batch->values[0][i]-batch->values[4][i])+absi(batch->values[1][i]-batch->values[5][i])/2;
  int a=delta-batch->values[8][i],b=cross-batch->values[9][i];bad[i]=a>b?a:b;
  difference[i]=0;for(unsigned j=0;j<4;j++)if(batch->values[j][i]!=batch->values[0][i]||batch->values[4+j][i]!=batch->values[0][i])difference[i]=1;
 }
 for(unsigned i=0;i<batch->count;i++)if(bad[i]<=0&&(difference[i]||batch->size[i]==2))sample(p,stride,batch->x[i],batch->y[i],dx,dy,w,h,batch->size[i],batch->limit[i],batch->blimit[i],batch->thresh[i],batch->values,i);
#endif
 batch->count=0;
}
int hvr_vp9_loop_filter_superblock(uint8_t *p[3],const size_t stride[3],const struct hvr_vp9_key_header *h,const struct hvr_vp9_loop_state *state,const struct hvr_vp9_motion_grid *g,unsigned plane,unsigned row,unsigned col){
 if(!p||!stride||!h||!state||!g||!g->cells||g->width!=(h->frame.width+7)/8||g->height!=(h->frame.height+7)/8)return -1;
 if(plane>=3||row>=g->height||col>=g->width||(row&7)||(col&7))return -1;
 if(h->segmentation_enabled)return -2;
 for(unsigned plane=0;plane<3;plane++)if(!p[plane]||stride[plane]<((g->width*8)>>(plane!=0)))return -1;
 if(!h->loop_filter_level)return 0;
 for(unsigned pass=0;pass<2;pass++){
  unsigned sub=plane!=0,len=64>>sub;
  for(unsigned edge=0;edge<(16u>>sub);edge++){
   struct filter_batch batch;batch.count=0;
   const struct hvr_vp9_motion_cell *last=0;int last_odd=-1,eligible=0,limit=0,lvl=0;unsigned size=0;
   for(unsigned i=0;i<len;i++){
   unsigned x=col*8+(pass?i<<sub:edge*(4<<sub));
   unsigned y=row*8+(pass?edge*(4<<sub):i<<sub);
   if(x>=g->width*8||y>=g->height*8||(!pass&&!x)||(pass&&!y))continue;
   unsigned lc=((x>>3)>>sub)<<sub,lr=((y>>3)>>sub)<<sub;
   const struct hvr_vp9_motion_cell *c=&g->cells[(size_t)lr*g->width+lc];
   int odd=pass&&sub&&(g->width&1)&&(edge&1)&&(x+8>=g->width*8);
   if(c!=last||odd!=last_odd){
   last=c;last_odd=odd;eligible=0;
   if(!c->valid||!c->block_width||!c->block_height||c->tx_size>3)return -1;
   unsigned bw=c->block_width,bh=c->block_height;
   if((bw&(bw-1))||(bh&(bh-1)))return -1;
   unsigned tx=c->tx_size;
   if(sub){unsigned small=(bw<bh?bw:bh)/2,maxtx=0;while((4u<<(maxtx+1))<=small&&maxtx<3)maxtx++;if(tx>maxtx)tx=maxtx;}
   unsigned dim=pass?(sub&&bh<16?16:bh):(sub&&bw<16?16:bw);
   unsigned block_edge=((pass?y:x)&(dim-1))==0;
   unsigned tx_edge=(edge&((1u<<tx)-1))==0;
   if(odd)tx_edge=0;
   int intra=c->ref[0]==4;
   if(!block_edge&&!(tx_edge&&(intra||!c->skip)))continue;
   size=tx==0&&(edge&7)==0?1:tx>2?2:tx;
   if(!pass&&sub&&size==2&&(x>>3)==g->width-1)size=1;
   if(pass&&sub&&size==2&&(y>>3)==g->height-1)size=1;
   lvl=(int)h->loop_filter_level;
   if(h->loop_delta_enabled){unsigned rf=intra?0:c->ref[0]+1;if(rf>3)return -1;lvl+=(int)state->ref_delta[rf]*(1<<(h->loop_filter_level>>5));if(!intra)lvl+=(int)state->mode_delta[c->mode!=0]*(1<<(h->loop_filter_level>>5));}
   lvl=clamp(lvl,0,63);if(!lvl)continue;
   int shift=h->sharpness>4?2:h->sharpness?1:0;limit=lvl>>shift;
   limit=h->sharpness?clamp(limit,1,9-(int)h->sharpness):clamp(limit,1,63);
   eligible=1;
   }
   if(!eligible)continue;
   unsigned n=batch.count++;int sx=x>>sub,sy=y>>sub,fw=(int)((g->width*8)>>sub),fh=(int)((g->height*8)>>sub);
   batch.x[n]=sx;batch.y[n]=sy;batch.size[n]=size;batch.limit[n]=limit;batch.blimit[n]=2*(lvl+2)+limit;batch.thresh[n]=lvl>>4;
   if((pass?sy>=4&&sy+3<fh:sx>=4&&sx+3<fw)){
    const uint8_t *at=p[plane]+(size_t)sy*stride[plane]+sx;ptrdiff_t step=pass?(ptrdiff_t)stride[plane]:1;
    for(int j=0;j<4;j++){batch.values[j][n]=at[-(j+1)*step];batch.values[4+j][n]=at[j*step];}
   }else for(int j=0;j<4;j++){batch.values[j][n]=readp(p[plane],stride[plane],sx,sy,!pass,pass,-1-j,fw,fh);batch.values[4+j][n]=readp(p[plane],stride[plane],sx,sy,!pass,pass,j,fw,fh);}
   batch.values[8][n]=batch.limit[n];batch.values[9][n]=batch.blimit[n];
   if(batch.count==16)flush_batch(&batch,p[plane],stride[plane],!pass,pass,fw,fh);
   }
   flush_batch(&batch,p[plane],stride[plane],!pass,pass,(int)((g->width*8)>>sub),(int)((g->height*8)>>sub));
  }
 }
 return 0;
}
int hvr_vp9_loop_filter_plane(uint8_t *p[3],const size_t stride[3],const struct hvr_vp9_key_header *h,const struct hvr_vp9_loop_state *state,const struct hvr_vp9_motion_grid *g,unsigned plane){
 if(!p||!stride||!h||!state||!g||!g->cells||!g->width||!g->height||plane>=3||g->width!=(h->frame.width+7)/8||g->height!=(h->frame.height+7)/8)return -1;
 for(unsigned row=0;row<g->height;row+=8)for(unsigned col=0;col<g->width;col+=8){int status=hvr_vp9_loop_filter_superblock(p,stride,h,state,g,plane,row,col);if(status)return status;}
 return 0;
}
int hvr_vp9_loop_filter(uint8_t *p[3],const size_t stride[3],const struct hvr_vp9_key_header *h,const struct hvr_vp9_loop_state *state,const struct hvr_vp9_motion_grid *g){
 for(unsigned plane=0;plane<3;plane++){int status=hvr_vp9_loop_filter_plane(p,stride,h,state,g,plane);if(status)return status;}
 return 0;
}
