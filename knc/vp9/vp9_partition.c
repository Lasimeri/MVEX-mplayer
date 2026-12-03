#include "vp9_partition.h"
/* VP9 fixed keyframe partition probabilities, section 10.4. */
static const unsigned char probs[16][3] = {
    {158, 97, 94}, {93, 24, 99}, {85, 119, 44}, {62, 59, 67},
    {149, 53, 53}, {94, 20, 48}, {83, 53, 24},  {52, 18, 18},
    {150, 40, 39}, {78, 12, 26}, {67, 33, 11},  {24, 7, 5},
    {174, 35, 49}, {68, 11, 27}, {57, 15, 9},   {12, 3, 3}};
static const unsigned char inter_probs[16][3] = {
    {199, 122, 141}, {147, 63, 159}, {148, 133, 118}, {121, 104, 114},
    {174, 73, 87},   {92, 41, 83},   {82, 99, 50},    {53, 39, 39},
    {177, 58, 59},   {68, 26, 63},   {52, 79, 25},    {17, 14, 12},
    {222, 34, 30},   {72, 16, 44},   {58, 32, 12},    {10, 7, 6}};
static int read_partition(const unsigned char table[16][3],
                          struct hvr_vp9_bool *b, unsigned size_log2, int above,
                          int left, int rows, int cols,
                          enum hvr_partition *out) {
  if (!b || !out || size_log2 < 3 || size_log2 > 6 || b->failed)
    return -1;
  unsigned ctx = (size_log2 - 3) * 4 + (left ? 2 : 0) + (above ? 1 : 0), bit;
  if (!rows && !cols) {
    *out = HVR_PART_SPLIT;
    return 0;
  }
  if (!rows) {
    if (hvr_vp9_bool_read(b, table[ctx][1], &bit))
      return -1;
    *out = bit ? HVR_PART_SPLIT : HVR_PART_HORZ;
    return 0;
  }
  if (!cols) {
    if (hvr_vp9_bool_read(b, table[ctx][2], &bit))
      return -1;
    *out = bit ? HVR_PART_SPLIT : HVR_PART_VERT;
    return 0;
  }
  if (hvr_vp9_bool_read(b, table[ctx][0], &bit))
    return -1;
  if (!bit) {
    *out = HVR_PART_NONE;
    return 0;
  }
  if (hvr_vp9_bool_read(b, table[ctx][1], &bit))
    return -1;
  if (!bit) {
    *out = HVR_PART_HORZ;
    return 0;
  }
  if (hvr_vp9_bool_read(b, table[ctx][2], &bit))
    return -1;
  *out = bit ? HVR_PART_SPLIT : HVR_PART_VERT;
  return 0;
}

int hvr_vp9_key_partition(struct hvr_vp9_bool *b, unsigned size, int above,
                          int left, int rows, int cols,
                          enum hvr_partition *out) {
  return read_partition(probs, b, size, above, left, rows, cols, out);
}
int hvr_vp9_inter_partition(struct hvr_vp9_bool *b, unsigned size, int above,
                            int left, int rows, int cols,
                            enum hvr_partition *out) {
  return read_partition(inter_probs, b, size, above, left, rows, cols, out);
}
