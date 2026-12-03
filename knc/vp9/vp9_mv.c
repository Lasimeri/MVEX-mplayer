#include "vp9_mv.h"
static int read_bit(struct hvr_vp9_bool *b,struct hvr_vp9_branch *p,unsigned *v){
 if(hvr_vp9_bool_read(b,p->p,v))return -1;
 p->count[*v]++;
 return 0;
}
/* Negative leaves encode -(symbol+1), so symbol zero is unambiguous. */
static int tree(struct hvr_vp9_bool *b,struct hvr_vp9_branch *p,const signed char *t,unsigned *value){
 unsigned n=0,bit;
 for(;;){if(read_bit(b,p+n/2,&bit))return -1;int next=t[n+bit];if(next<0){*value=(unsigned)(-next-1);return 0;}n=(unsigned)next;}
}
static int component(struct hvr_vp9_bool *b,struct hvr_vp9_noncoef_model *m,unsigned c,int hp,int *out){
 static const signed char classes[20]={-1,2,-2,4,6,8,-3,-4,10,12,-5,-6,-7,14,16,18,-8,-9,-10,-11};
 static const signed char fractions[6]={-1,2,-2,4,-3,-4};
 unsigned sign,cls,bit,fr,high=1,integer=0;
 if(read_bit(b,&m->mv_sign[c],&sign)||tree(b,m->mv_class[c],classes,&cls))return -1;
 if(cls==0){
  if(read_bit(b,&m->mv_class0_bit[c],&integer)||tree(b,m->mv_class0_fr[c][integer],fractions,&fr))return -1;
  if(hp&&read_bit(b,&m->mv_class0_hp[c],&high))return -1;
  if(!hp)m->mv_class0_hp[c].count[1]++;
 }else{
  for(unsigned i=0;i<cls;i++){if(read_bit(b,&m->mv_bits[c][i],&bit))return -1;integer|=bit<<i;}
  if(tree(b,m->mv_fr[c],fractions,&fr))return -1;
  if(hp&&read_bit(b,&m->mv_hp[c],&high))return -1;
  if(!hp)m->mv_hp[c].count[1]++;
 }
 unsigned mag=(cls?2u<<(cls+2):0)+((integer<<3)|(fr<<1)|high)+1;
 *out=sign?-(int)mag:(int)mag;return 0;
}
int hvr_vp9_mv_difference(struct hvr_vp9_bool *b,struct hvr_vp9_noncoef_model *m,int hp,int *row,int *column){
 static const signed char joints[6]={-1,2,-2,4,-3,-4};
 if(!b||!m||!row||!column)return -1;
 unsigned joint;if(tree(b,m->mv_joint,joints,&joint))return -1;
 *row=*column=0;
 if((joint==2||joint==3)&&component(b,m,0,hp,row))return -1;
 if((joint==1||joint==3)&&component(b,m,1,hp,column))return -1;
 return 0;
}
