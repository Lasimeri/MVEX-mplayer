#include "vp9_prob.h"
#include "vp9_tables.h"
#include <stddef.h>
#include <string.h>
static void init(struct hvr_vp9_branch *b,unsigned p){b->p=(uint16_t)p;}
void hvr_vp9_noncoef_init(struct hvr_vp9_noncoef_model *m){
  static const unsigned cm[5]={239,183,119,96,41}, cr[5]={50,126,123,221,226};
  static const unsigned filters[4][2]={{235,162},{36,255},{34,3},{149,144}};
  memset(m,0,sizeof *m);
  for(unsigned i=0;i<3;i++)init(&m->skip[i],hvr_default_skip_prob[i]);
  for(unsigned i=0;i<4;i++)init(&m->is_inter[i],hvr_default_is_inter_prob[i]);
  for(unsigned i=0;i<4;i++)for(unsigned j=0;j<2;j++)for(unsigned k=0;k<3;k++)init(&m->tx[i][j][k],hvr_default_tx_probs[(i*2+j)*3+k]);
  for(unsigned i=0;i<5;i++){
    init(&m->comp_mode[i],cm[i]);init(&m->comp_ref[i],cr[i]);
    for(unsigned j=0;j<2;j++)init(&m->single_ref[i][j],hvr_default_single_ref_prob[i*2+j]);
  }
  for(unsigned i=0;i<7;i++)for(unsigned j=0;j<3;j++)init(&m->inter_mode[i][j],hvr_default_inter_mode_probs[i*3+j]);
  for(unsigned i=0;i<4;i++)for(unsigned j=0;j<2;j++)init(&m->filter[i][j],filters[i][j]);
  for(unsigned i=0;i<16;i++)for(unsigned j=0;j<3;j++)init(&m->partition[i][j],hvr_default_partition_probs[i*3+j]);
  for(unsigned i=0;i<4;i++)for(unsigned j=0;j<9;j++)init(&m->intra_mode[i][j],hvr_default_y_mode_probs[i*9+j]);
  for(unsigned i=0;i<10;i++)for(unsigned j=0;j<9;j++)init(&m->uv_mode[i][j],hvr_default_uv_mode_probs[i*9+j]);
  init(&m->mv_joint[0],32);init(&m->mv_joint[1],64);init(&m->mv_joint[2],96);
  static const unsigned cls[2][10]={{224,144,192,168,192,176,192,198,198,245},{216,128,176,160,176,176,192,198,198,208}};
  static const unsigned bits[10]={136,140,148,160,176,192,224,234,234,240};
  static const unsigned c0fr[2][3]={{128,128,64},{96,112,64}},fr[3]={64,96,64};
  for(unsigned i=0;i<2;i++){
    init(&m->mv_sign[i],128);init(&m->mv_class0_bit[i],i?208:216);
    init(&m->mv_class0_hp[i],160);init(&m->mv_hp[i],128);
    for(unsigned j=0;j<10;j++){init(&m->mv_class[i][j],cls[i][j]);init(&m->mv_bits[i][j],bits[j]);}
    for(unsigned j=0;j<3;j++){init(&m->mv_fr[i][j],fr[j]);for(unsigned k=0;k<2;k++)init(&m->mv_class0_fr[i][k][j],c0fr[k][j]);}
  }
}
static void clear(struct hvr_vp9_branch *b,size_t n){for(size_t i=0;i<n;i++)b[i].count[0]=b[i].count[1]=0;}
static void merge_counts(struct hvr_vp9_branch *dst,const struct hvr_vp9_branch *src,size_t n){for(size_t i=0;i<n;i++){dst[i].count[0]+=src[i].count[0];dst[i].count[1]+=src[i].count[1];}}
void hvr_vp9_noncoef_merge_counts(struct hvr_vp9_noncoef_model *d,const struct hvr_vp9_noncoef_model *s){
 merge_counts(d->skip,s->skip,3);merge_counts(d->is_inter,s->is_inter,4);merge_counts(&d->tx[0][0][0],&s->tx[0][0][0],24);
 merge_counts(&d->single_ref[0][0],&s->single_ref[0][0],10);merge_counts(d->comp_mode,s->comp_mode,5);merge_counts(d->comp_ref,s->comp_ref,5);
 merge_counts(&d->inter_mode[0][0],&s->inter_mode[0][0],21);merge_counts(&d->filter[0][0],&s->filter[0][0],8);merge_counts(&d->partition[0][0],&s->partition[0][0],48);
 merge_counts(&d->intra_mode[0][0],&s->intra_mode[0][0],36);merge_counts(&d->uv_mode[0][0],&s->uv_mode[0][0],90);
 merge_counts(d->mv_joint,s->mv_joint,3);merge_counts(d->mv_sign,s->mv_sign,2);merge_counts(&d->mv_class[0][0],&s->mv_class[0][0],20);
 merge_counts(d->mv_class0_bit,s->mv_class0_bit,2);merge_counts(&d->mv_bits[0][0],&s->mv_bits[0][0],20);
 merge_counts(&d->mv_class0_fr[0][0][0],&s->mv_class0_fr[0][0][0],12);merge_counts(&d->mv_fr[0][0],&s->mv_fr[0][0],6);
 merge_counts(d->mv_class0_hp,s->mv_class0_hp,2);merge_counts(d->mv_hp,s->mv_hp,2);
 for(unsigned i=0;i<16;i++)for(unsigned j=0;j<4;j++)d->partition_symbols[i][j]+=s->partition_symbols[i][j];
}
void hvr_vp9_noncoef_clear_counts(struct hvr_vp9_noncoef_model *m){
 clear(m->skip,3);clear(m->is_inter,4);clear(&m->tx[0][0][0],24);clear(&m->single_ref[0][0],10);
 clear(m->comp_mode,5);clear(m->comp_ref,5);clear(&m->inter_mode[0][0],21);clear(&m->filter[0][0],8);clear(&m->partition[0][0],48);
 clear(&m->intra_mode[0][0],36);clear(&m->uv_mode[0][0],90);
 clear(m->mv_joint,3);
 clear(m->mv_sign,2);clear(&m->mv_class[0][0],20);clear(m->mv_class0_bit,2);
 clear(&m->mv_bits[0][0],20);clear(&m->mv_class0_fr[0][0][0],12);clear(&m->mv_fr[0][0],6);
 clear(m->mv_class0_hp,2);clear(m->mv_hp,2);
 memset(m->partition_symbols,0,sizeof m->partition_symbols);
}
static void adapt(struct hvr_vp9_branch *b,size_t n){
 for(size_t i=0;i<n;i++){
  uint64_t a=b[i].count[0],c=b[i].count[1],total=a+c;if(!total||!b[i].p)continue;
  unsigned p=(unsigned)((a*256+total/2)/total);if(p<1)p=1;if(p>255)p=255;
  unsigned weight=128*(total<20?(unsigned)total:20)/20;
  b[i].p=(uint16_t)((b[i].p*(256-weight)+p*weight+128)>>8);
 }
}
void hvr_vp9_noncoef_adapt(struct hvr_vp9_noncoef_model *m,int allow_high_precision){
 for(unsigned i=0;i<16;i++){
  uint32_t *s=m->partition_symbols[i];
  m->partition[i][0].count[0]=s[0];m->partition[i][0].count[1]=s[1]+s[2]+s[3];
  m->partition[i][1].count[0]=s[1];m->partition[i][1].count[1]=s[2]+s[3];
  m->partition[i][2].count[0]=s[2];m->partition[i][2].count[1]=s[3];
 }
 adapt(m->skip,3);adapt(m->is_inter,4);adapt(&m->tx[0][0][0],24);adapt(&m->single_ref[0][0],10);
 adapt(m->comp_mode,5);adapt(m->comp_ref,5);adapt(&m->inter_mode[0][0],21);adapt(&m->filter[0][0],8);adapt(&m->partition[0][0],48);
 adapt(&m->intra_mode[0][0],36);adapt(&m->uv_mode[0][0],90);
 adapt(m->mv_joint,3);
 adapt(m->mv_sign,2);adapt(&m->mv_class[0][0],20);adapt(m->mv_class0_bit,2);
 adapt(&m->mv_bits[0][0],20);adapt(&m->mv_class0_fr[0][0][0],12);adapt(&m->mv_fr[0][0],6);
 if(allow_high_precision){adapt(m->mv_class0_hp,2);adapt(m->mv_hp,2);}
}
