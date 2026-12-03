#ifndef HVR_VP9_LOOPFILTER_H
#define HVR_VP9_LOOPFILTER_H
#include "vp9.h"
#include "vp9_intertile.h"
struct hvr_vp9_loop_state { int8_t ref_delta[4],mode_delta[2]; };
void hvr_vp9_loop_reset(struct hvr_vp9_loop_state *state);
void hvr_vp9_loop_update(struct hvr_vp9_loop_state *state,const struct hvr_vp9_key_header *header);
/* Operates after full-frame reconstruction; planes have 64-pixel padding. */
int hvr_vp9_loop_filter(uint8_t *planes[3],const size_t stride[3],
                        const struct hvr_vp9_key_header *header,
                        const struct hvr_vp9_loop_state *state,
                        const struct hvr_vp9_motion_grid *grid);
/* Parallel slice entry: pass=0 slices superblock rows [sb_start, sb_end),
 * pass=1 slices superblock cols [sb_start, sb_end), across all 3 planes! */
int hvr_vp9_loop_filter_slice(uint8_t *planes[3],const size_t stride[3],
                              const struct hvr_vp9_key_header *header,
                              const struct hvr_vp9_loop_state *state,
                              const struct hvr_vp9_motion_grid *grid,
                              unsigned pass,unsigned sb_start,unsigned sb_end);
int hvr_vp9_loop_filter_plane(uint8_t *planes[3],const size_t stride[3],
                              const struct hvr_vp9_key_header *header,
                              const struct hvr_vp9_loop_state *state,
                              const struct hvr_vp9_motion_grid *grid,unsigned plane);
int hvr_vp9_loop_filter_superblock(uint8_t *planes[3],const size_t stride[3],
                                   const struct hvr_vp9_key_header *header,
                                   const struct hvr_vp9_loop_state *state,
                                   const struct hvr_vp9_motion_grid *grid,
                                   unsigned plane,unsigned row,unsigned col);
#endif
