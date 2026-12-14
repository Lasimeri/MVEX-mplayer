#include "vp9_transform.h"
static inline int32_t floor_pow2(int32_t x, unsigned n) {
  return x >> n;
}
static void wht(int32_t t[4], unsigned shift) {
  int32_t a = floor_pow2(t[0], shift), c = floor_pow2(t[1], shift),
          d = floor_pow2(t[2], shift), b = floor_pow2(t[3], shift);
  a += c;
  d -= b;
  int32_t e = floor_pow2(a - d, 1);
  b = e - b;
  c = e - c;
  a -= b;
  d += c;
  t[0] = a;
  t[1] = b;
  t[2] = c;
  t[3] = d;
}
int hvr_vp9_inverse_wht4(const int32_t in[16], int32_t out[16]) {
  if (!in || !out)
    return -1;
  int32_t temp[16];
  for (int i = 0; i < 16; i++)
    if (in[i] < -32768 || in[i] > 32767)
      return -1;
  for (int y = 0; y < 4; y++) {
    int32_t t[4];
    for (int x = 0; x < 4; x++)
      t[x] = in[4 * y + x];
    wht(t, 2);
    for (int x = 0; x < 4; x++)
      temp[4 * y + x] = t[x];
  }
  for (int x = 0; x < 4; x++) {
    int32_t t[4];
    for (int y = 0; y < 4; y++)
      t[y] = temp[4 * y + x];
    wht(t, 0);
    for (int y = 0; y < 4; y++)
      out[4 * y + x] = t[y];
  }
  return 0;
}
/* Round2 as defined by VP9: floor((x + 2^(n-1)) / 2^n), exact 1-cycle shift! */
static inline int32_t round2(int64_t x, unsigned n) {
  return (int32_t)((x + ((int64_t)1 << (n - 1))) >> n);
}
static void idct4(int32_t t[4]) {
  int32_t a = t[0], b = t[2], c = t[1], d = t[3];
  int32_t p = round2((int64_t)(a + b) * 11585, 14),
          q = round2((int64_t)(a - b) * 11585, 14);
  int32_t r = round2((int64_t)c * 6270 - (int64_t)d * 15137, 14),
          s = round2((int64_t)c * 15137 + (int64_t)d * 6270, 14);
  t[0] = p + s;
  t[3] = p - s;
  t[1] = q + r;
  t[2] = q - r;
}
int hvr_vp9_inverse_dct4(const int32_t in[16], int32_t out[16]) {
  if (!in || !out)
    return -1;
  int32_t temp[16];
  for (int i = 0; i < 16; i++)
    if (in[i] < -32768 || in[i] > 32767)
      return -1;
  for (int y = 0; y < 4; y++) {
    int32_t t[4];
    for (int x = 0; x < 4; x++)
      t[x] = in[y * 4 + x];
    idct4(t);
    for (int x = 0; x < 4; x++)
      temp[y * 4 + x] = t[x];
  }
  for (int x = 0; x < 4; x++) {
    int32_t t[4];
    for (int y = 0; y < 4; y++)
      t[y] = temp[y * 4 + x];
    idct4(t);
    for (int y = 0; y < 4; y++)
      out[y * 4 + x] = round2(t[y], 4);
  }
  return 0;
}
static const int16_t cosine[33] = {
    16384, 16364, 16305, 16207, 16069, 15893, 15679, 15426, 15137, 14811, 14449,
    14053, 13623, 13160, 12665, 12140, 11585, 11003, 10394, 9760,  9102,  8423,
    7723,  7005,  6270,  5520,  4756,  3981,  3196,  2404,  1606,  804,   0};
static inline int cos64(int angle) {
  unsigned a = (unsigned)angle & 127;
  return a <= 32   ? cosine[a]
         : a <= 64 ? -cosine[64 - a]
         : a <= 96 ? -cosine[a - 64]
                   : cosine[128 - a];
}
static const uint8_t rev2[4]  = {0, 2, 1, 3};
static const uint8_t rev3[8]  = {0, 4, 2, 6, 1, 5, 3, 7};
static const uint8_t rev4[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
static const uint8_t rev5[32] = {
    0, 16, 8, 24, 4, 20, 12, 28, 2, 18, 10, 26, 6, 22, 14, 30,
    1, 17, 9, 25, 5, 21, 13, 29, 3, 19, 11, 27, 7, 23, 15, 31};
static inline unsigned reverse_bits(unsigned n, unsigned v) {
  return n == 5 ? rev5[v] : n == 4 ? rev4[v] : n == 3 ? rev3[v] : rev2[v];
}
static void butterfly(int32_t *t, unsigned a, unsigned b, int angle, int flip) {
  int32_t x = round2((int64_t)t[a] * cos64(angle) -
                         (int64_t)t[b] * cos64(angle - 32),
                     14),
          y = round2((int64_t)t[a] * cos64(angle - 32) +
                         (int64_t)t[b] * cos64(angle),
                     14);
  t[a] = flip ? y : x;
  t[b] = flip ? x : y;
}
static void hadamard(int32_t *t, unsigned a, unsigned b, int flip) {
  int32_t x = t[a], y = t[b];
  t[a] = flip ? y - x : x + y;
  t[b] = flip ? x + y : x - y;
}
static void idct_stage(int32_t *t, unsigned n) {
  unsigned n0 = 1u << n, n1 = n0 / 2, n2 = n0 / 4, n3 = n >= 3 ? n0 / 8 : 0;
  if (n == 2)
    butterfly(t, 0, 1, 16, 1);
  else
    idct_stage(t, n - 1);
  for (unsigned i = 0; i < n2; i++)
    butterfly(t, n1 + i, n0 - 1 - i, 32 - (int)reverse_bits(5, n1 + i), 0);
  if (n >= 3)
    for (unsigned i = 0; i < n3; i++)
      for (unsigned j = 0; j < 2; j++)
        hadamard(t, n1 + 4 * i + 2 * j, n1 + 1 + 4 * i + 2 * j, j);
  if (n == 5) {
    for (unsigned i = 0; i < 2; i++)
      for (unsigned j = 0; j < 2; j++)
        butterfly(t, n0 - n + 3 - n2 * j - 4 * i, n1 + n - 4 + n2 * j + 4 * i,
                  28 - 16 * (int)i + 56 * (int)j, 1);
    for (unsigned i = 0; i < 2; i++)
      for (unsigned j = 0; j < 4; j++)
        hadamard(t, n1 + n3 * j + i, n1 + n2 - 5 + n3 * j - i, j & 1);
  }
  if (n >= 4) {
    for (unsigned i = 0; i <= (n == 5); i++)
      for (unsigned j = 0; j < 2; j++)
        butterfly(t, n0 - n + 2 - i - n2 * j, n1 + n - 3 + i + n2 * j,
                  24 + 48 * (int)j, 1);
    for (unsigned i = 0; i <= 2 * n - 7; i++)
      for (unsigned j = 0; j < 2; j++)
        hadamard(t, n1 + n2 * j + i, n1 + n2 - 1 + n2 * j - i, j & 1);
  }
  if (n >= 3)
    for (unsigned i = 0; i < n3; i++)
      butterfly(t, n0 - n3 - 1 - i, n1 + n3 + i, 16, 1);
  for (unsigned i = 0; i < n1; i++)
    hadamard(t, i, n0 - 1 - i, 0);
}
static void idct1(int32_t *t, unsigned n) {
  int32_t copy[32];
  unsigned size = 1u << n;
  for (unsigned i = 0; i < size; i++)
    copy[i] = t[i];
  for (unsigned i = 0; i < size; i++)
    t[i] = copy[reverse_bits(n, i)];
  idct_stage(t, n);
}
static void sb(int32_t *t,int64_t *s,unsigned a,unsigned b,int angle,int flip){
  int64_t x=(int64_t)t[a]*cos64(angle)-(int64_t)t[b]*cos64(angle-32);
  int64_t y=(int64_t)t[a]*cos64(angle-32)+(int64_t)t[b]*cos64(angle);
  s[a]=flip?y:x;s[b]=flip?x:y;
}
static void sh(int32_t *t,const int64_t *s,unsigned a,unsigned b){
  t[a]=round2(s[a]+s[b],14);t[b]=round2(s[a]-s[b],14);
}
static void iadst1(int32_t *t,unsigned n){
  if(n==2){
    int64_t s0=(int64_t)5283*t[0],s1=(int64_t)9929*t[0],s2=(int64_t)13377*t[1];
    int64_t s3=(int64_t)15212*t[2],s4=(int64_t)5283*t[2],s5=(int64_t)9929*t[3],s6=(int64_t)15212*t[3];
    int64_t s7=(int64_t)13377*(t[0]-t[2]+t[3]);
    int64_t x0=s0+s3+s5,x1=s1-s4-s6;
    t[0]=round2(x0+s2,14);t[1]=round2(x1+s2,14);t[2]=round2(s7,14);t[3]=round2(x0+x1-s2,14);return;
  }
  unsigned len=1u<<n;int32_t tmp[16];int64_t s[16];
  for(unsigned i=0;i<len;i++)tmp[i]=t[i];
  for(unsigned i=0;i<len/2;i++){t[2*i]=tmp[len-1-2*i];t[2*i+1]=tmp[2*i];}
  if(n==3){
    for(unsigned i=0;i<4;i++)sb(t,s,2*i,1+2*i,30-8*(int)i,1);
    for(unsigned i=0;i<4;i++)sh(t,s,i,4+i);
    for(unsigned i=0;i<2;i++)sb(t,s,4+3*i,5+i,24-16*(int)i,1);
    for(unsigned i=0;i<2;i++)sh(t,s,4+i,6+i);
    for(unsigned i=0;i<2;i++)hadamard(t,i,2+i,0);
    for(unsigned i=0;i<2;i++)butterfly(t,2+4*i,3+4*i,16,1);
    for(unsigned i=0;i<8;i++)tmp[i]=t[i];
    for(unsigned a=0;a<2;a++)for(unsigned b=0;b<2;b++)for(unsigned c=0;c<2;c++)
      t[4*a+2*b+c]=tmp[4*(c^b)+2*(b^a)+a];
    for(unsigned i=0;i<4;i++)t[1+2*i]=-t[1+2*i];
  }else{
    for(unsigned i=0;i<8;i++)sb(t,s,2*i,1+2*i,31-4*(int)i,1);
    for(unsigned i=0;i<8;i++)sh(t,s,i,8+i);
    for(unsigned i=0;i<4;i++)sb(t,s,8+2*i,9+2*i,28-16*(int)i,1);
    for(unsigned i=0;i<4;i++)sh(t,s,8+i,12+i);
    for(unsigned i=0;i<4;i++)hadamard(t,i,4+i,0);
    for(unsigned i=0;i<2;i++)for(unsigned j=0;j<2;j++)sb(t,s,4+8*i+3*j,5+8*i+j,24-16*(int)j,1);
    for(unsigned j=0;j<2;j++)for(unsigned i=0;i<2;i++)sh(t,s,4+8*j+i,6+8*j+i);
    for(unsigned j=0;j<2;j++)for(unsigned i=0;i<2;i++)hadamard(t,8*j+i,2+8*j+i,0);
    for(unsigned i=0;i<2;i++)for(unsigned j=0;j<2;j++)butterfly(t,2+4*j+8*i,3+4*j+8*i,48+64*(int)(i^j),0);
    for(unsigned i=0;i<16;i++)tmp[i]=t[i];
    for(unsigned a=0;a<2;a++)for(unsigned b=0;b<2;b++)for(unsigned c=0;c<2;c++)for(unsigned e=0;e<2;e++)
      t[8*a+4*b+2*c+e]=tmp[8*(e^c)+4*(c^b)+2*(b^a)+a];
    for(unsigned j=0;j<2;j++)for(unsigned i=0;i<2;i++)t[1+12*j+2*i]=-t[1+12*j+2*i];
  }
}
int hvr_vp9_inverse_transform(const int32_t *in,int32_t *out,unsigned side,unsigned type){
  if(!in||!out||(side!=4&&side!=8&&side!=16&&side!=32)||type>3||(side==32&&type))return -1;
  unsigned n=side==4?2:side==8?3:side==16?4:5;int32_t tmp[1024],t[32];
  for(unsigned y=0;y<side;y++){
    const int32_t *row=in+y*side;
    int32_t nz=0;
    for(unsigned x=0;x<side;x++){ int32_t v=row[x]; if(v<-32768||v>32767)return -1; nz|=v; t[x]=v; }
    if(!nz){ for(unsigned x=0;x<side;x++) tmp[y*side+x]=0; continue; }
    if(type==2||type==3)iadst1(t,n);else if(side==4)idct4(t);else idct1(t,n);
    for(unsigned x=0;x<side;x++)tmp[y*side+x]=t[x];
  }
  unsigned shift=n+2<6?n+2:6;
  for(unsigned x=0;x<side;x++){
    int32_t nz=0;
    for(unsigned y=0;y<side;y++){ int32_t v=tmp[y*side+x]; nz|=v; t[y]=v; }
    if(!nz){ for(unsigned y=0;y<side;y++) out[y*side+x]=0; continue; }
    if(type==1||type==3)iadst1(t,n);else if(side==4)idct4(t);else idct1(t,n);
    for(unsigned y=0;y<side;y++)out[y*side+x]=round2(t[y],shift);
  }
  return 0;
}
int hvr_vp9_inverse_dct(const int32_t *in, int32_t *out, unsigned side) {
  if (!in || !out || (side != 4 && side != 8 && side != 16 && side != 32))
    return -1;
  unsigned n = side == 4 ? 2 : side == 8 ? 3 : side == 16 ? 4 : 5;
  int32_t tmp[1024], t[32];
  for (unsigned y = 0; y < side; y++) {
    const int32_t *row = in + y * side;
    int32_t nz = 0;
    for (unsigned x = 0; x < side; x++) {
      int32_t v = row[x];
      if (v < -32768 || v > 32767) return -1;
      nz |= v;
      t[x] = v;
    }
    if (!nz) {
      for (unsigned x = 0; x < side; x++) tmp[y * side + x] = 0;
      continue;
    }
    if (side == 4) idct4(t); else idct1(t, n);
    for (unsigned x = 0; x < side; x++)
      tmp[y * side + x] = t[x];
  }
  unsigned shift = n + 2 < 6 ? n + 2 : 6;
  for (unsigned x = 0; x < side; x++) {
    int32_t nz = 0;
    for (unsigned y = 0; y < side; y++) {
      int32_t v = tmp[y * side + x];
      nz |= v;
      t[y] = v;
    }
    if (!nz) {
      for (unsigned y = 0; y < side; y++) out[y * side + x] = 0;
      continue;
    }
    if (side == 4) idct4(t); else idct1(t, n);
    for (unsigned y = 0; y < side; y++)
      out[y * side + x] = round2(t[y], shift);
  }
  return 0;
}
