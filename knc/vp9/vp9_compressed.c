#include "vp9_compressed.h"
#include "vp9_bool.h"
static int no_updates(struct hvr_vp9_bool *b, unsigned count) {
  for (unsigned i = 0; i < count; i++) {
    unsigned bit;
    if (hvr_vp9_bool_read(b, 252, &bit))
      return -1;
    if (bit)
      return -2;
  }
  return 0;
}
static int common(struct hvr_vp9_bool *b, int lossless, unsigned *tx) {
  if (hvr_vp9_tx_mode(b, lossless, tx))
    return -1;
  int rc;
  if (*tx == 4 && (rc = no_updates(b, 12)))
    return rc;
  unsigned max = *tx < 3 ? *tx : 3;
  for (unsigned i = 0; i <= max; i++) {
    unsigned bit;
    if (hvr_vp9_bool_read(b, 128, &bit))
      return -1;
    if (bit)
      return -2;
  }
  return no_updates(b, 3);
}
int hvr_vp9_key_no_updates(const uint8_t *d, size_t size, int lossless,
                           unsigned *tx) {
  if (!tx)
    return -1;
  struct hvr_vp9_bool b;
  if (hvr_vp9_bool_init(&b, d, size))
    return -1;
  return common(&b, lossless, tx);
}
int hvr_vp9_inter_no_updates(const uint8_t *d, size_t size, int lossless,
                             int switchable, int high_precision,
                             int compound_allowed, unsigned *tx,
                             unsigned *reference_mode) {
  if (!tx || !reference_mode)
    return -1;
  struct hvr_vp9_bool b;
  if (hvr_vp9_bool_init(&b, d, size))
    return -1;
  int rc = common(&b, lossless, tx);
  if (rc)
    return rc;
  if ((rc = no_updates(&b, 21)))
    return rc;
  if (switchable && (rc = no_updates(&b, 8)))
    return rc;
  if ((rc = no_updates(&b, 4)))
    return rc;
  *reference_mode = 0;
  if (compound_allowed) {
    unsigned bit;
    if (hvr_vp9_bool_read(&b, 128, &bit))
      return -1;
    if (bit) {
      if (hvr_vp9_bool_read(&b, 128, &bit))
        return -1;
      *reference_mode = bit ? 2 : 1;
    }
  }
  if (*reference_mode == 2 && (rc = no_updates(&b, 5)))
    return rc;
  if (*reference_mode != 1 && (rc = no_updates(&b, 10)))
    return rc;
  if (*reference_mode != 0 && (rc = no_updates(&b, 5)))
    return rc;
  if ((rc = no_updates(&b, 36 + 48 + 65 + (high_precision ? 4 : 0))))
    return rc;
  return 0;
}
