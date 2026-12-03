#ifndef HVR_VP9_PARTITION_H
#define HVR_VP9_PARTITION_H
#include "vp9_bool.h"
enum hvr_partition {
  HVR_PART_NONE,
  HVR_PART_HORZ,
  HVR_PART_VERT,
  HVR_PART_SPLIT
};
/* Keyframe partition. size_log2 is 3..6; split flags are neighboring
 * partition-context bits at this size, not raw block-size flags. */
int hvr_vp9_key_partition(struct hvr_vp9_bool *b, unsigned size_log2,
                          int above_split, int left_split, int has_rows,
                          int has_cols, enum hvr_partition *part);
int hvr_vp9_inter_partition(struct hvr_vp9_bool *b, unsigned size_log2,
                            int above_split, int left_split, int has_rows,
                            int has_cols, enum hvr_partition *part);
#endif
