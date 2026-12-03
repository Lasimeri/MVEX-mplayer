#include "vp9_bool.h"
#include "vp9_intra.h"
int hvr_vp9_intra_mode_read(struct hvr_vp9_bool *b, const uint8_t prob[9],
                            enum hvr_vp9_intra_mode *out) {
  if (!b || !prob || !out)
    return -1;
  unsigned v;
  if (hvr_vp9_bool_read(b, prob[0], &v))
    return -1;
  if (!v) {
    *out = HVR_DC;
    return 0;
  }
  if (hvr_vp9_bool_read(b, prob[1], &v))
    return -1;
  if (!v) {
    *out = HVR_TRUE_MOTION;
    return 0;
  }
  if (hvr_vp9_bool_read(b, prob[2], &v))
    return -1;
  if (!v) {
    *out = HVR_VERTICAL;
    return 0;
  }
  if (hvr_vp9_bool_read(b, prob[3], &v))
    return -1;
  if (!v) {
    if (hvr_vp9_bool_read(b, prob[4], &v))
      return -1;
    if (!v) {
      *out = HVR_HORIZONTAL;
      return 0;
    }
    if (hvr_vp9_bool_read(b, prob[5], &v))
      return -1;
    *out = v ? HVR_D117 : HVR_D135;
    return 0;
  }
  if (hvr_vp9_bool_read(b, prob[6], &v))
    return -1;
  if (!v) {
    *out = HVR_D45;
    return 0;
  }
  if (hvr_vp9_bool_read(b, prob[7], &v))
    return -1;
  if (!v) {
    *out = HVR_D63;
    return 0;
  }
  if (hvr_vp9_bool_read(b, prob[8], &v))
    return -1;
  *out = v ? HVR_D207 : HVR_D153;
  return 0;
}
