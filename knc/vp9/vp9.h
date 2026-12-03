#ifndef HVR_VP9_H
#define HVR_VP9_H
#include <stddef.h>
#include <stdint.h>
struct hvr_vp9_frame_span {
  size_t offset, size;
};
struct hvr_vp9_superframe {
  unsigned count;
  struct hvr_vp9_frame_span frames[8];
};
struct hvr_vp9_prefix {
  unsigned profile, show_existing, reference_index, is_inter, show_frame,
      error_resilient;
};
int hvr_vp9_split(const uint8_t *data, size_t size,
                  struct hvr_vp9_superframe *out);
int hvr_vp9_prefix(const uint8_t *data, size_t size,
                   struct hvr_vp9_prefix *out);
/* Keyframe uncompressed prefix and dimensions only; not a frame decoder. */
struct hvr_vp9_keyframe {
  unsigned profile, bit_depth, colorspace, full_range, subsampling_x,
      subsampling_y, width, height, render_width, render_height;
  unsigned error_resilient;
  size_t bits_read;
};
int hvr_vp9_keyframe(const uint8_t *data, size_t size,
                     struct hvr_vp9_keyframe *out);

struct hvr_vp9_key_header {
  struct hvr_vp9_keyframe frame;
  unsigned loop_filter_level, sharpness, base_qindex, tile_cols, tile_rows,
      compressed_header_bytes, segmentation_enabled, refresh_context,
      parallel_mode, context_index;
  int y_dc_delta, uv_dc_delta, uv_ac_delta;
  unsigned loop_delta_enabled, loop_delta_mask;
  int8_t loop_deltas[6];
  size_t compressed_header_offset;
};
int hvr_vp9_read_key_header(const uint8_t *data, size_t size,
                            struct hvr_vp9_key_header *out);
struct hvr_vp9_reference {
  unsigned width, height;
};
struct hvr_vp9_inter_header {
  struct hvr_vp9_key_header common;
  unsigned refresh_flags, ref_index[3], sign_bias[3], high_precision_mv,
      filter_switchable, filter_index, show_frame;
};
/* Returns -2 for show-existing or intra-only frames, which are not implemented.
 */
int hvr_vp9_read_inter_header(const uint8_t *data, size_t size,
                              const struct hvr_vp9_reference refs[8],
                              struct hvr_vp9_inter_header *out);
/* Locate coded keyframe tile partitions; each begins with a Boolean marker. */
int hvr_vp9_key_tiles(const uint8_t *data, size_t size,
                      const struct hvr_vp9_key_header *header,
                      struct hvr_vp9_frame_span *tiles, size_t capacity,
                      size_t *count);
#endif
