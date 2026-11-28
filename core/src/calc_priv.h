/* What calc.c shares with calcapps.c, inside the core. */
#ifndef E200_CALC_PRIV_H
#define E200_CALC_PRIV_H

#include "e200/calc.h"

/* End the number being typed (X holds it already). */
void e200_calc_finish_(e200_calc *c);
/* Put v in X as RCL does: the stack lifts unless Enter came last. */
void e200_calc_bring_(e200_calc *c, e200_dec v);
/* v rounded as the format shows it: Fix's places, or Sci's and Eng's
 * digits; All leaves it. */
e200_dec e200_calc_shown_(const e200_calc *c, e200_dec v);
/* The next of RAND's numbers (SplitMix64), in [0, 1) with 12 digits. */
e200_dec e200_calc_random_(uint64_t *state);

#endif
