#ifndef HVR_VP9_TOKEN_H
#define HVR_VP9_TOKEN_H
#include "vp9_bool.h"
#include <stdint.h>
/* Called after a positive more-coefficients flag. Probabilities 0..1 are
 * coefficient probabilities and 2..9 are the derived Pareto values. */
int hvr_vp9_token(struct hvr_vp9_bool *b, const uint8_t probabilities[10],
                  unsigned bit_depth, int *value, unsigned *token);
#endif
