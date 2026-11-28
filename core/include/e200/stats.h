/* HP Calc's List Stat arithmetic (User's Guide, chapter 17) on the decimal
 * numbers of dec.h: one column's mean, standard deviation (of a sample or
 * a whole population), least, median and greatest; with a second column
 * of weights the weighted mean and grouped deviation; and the four curve
 * models fitted to pairs, with forecasts either way.
 *
 * Each returns E200_DEC_NO_DATA when there are too few numbers (none, or
 * one for a sample's deviation, or fewer than two pairs for a curve), and
 * the failures of dec.h (a logarithm of a number not above 0 for the
 * models that take one). */
#ifndef E200_STATS_H
#define E200_STATS_H

#include <stdbool.h>

#include "e200/dec.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    E200_FIT_LINEAR = 0, /* y = B + M x */
    E200_FIT_LOG,        /* y = B + M ln x */
    E200_FIT_EXP,        /* y = B e^(M x) */
    E200_FIT_POWER       /* y = B x^M */
} e200_fit_model;

e200_dec_status e200_stat_sum(const e200_dec *x, int n, e200_dec *out);
e200_dec_status e200_stat_mean(const e200_dec *x, int n, e200_dec *out);
e200_dec_status e200_stat_stdev(const e200_dec *x, int n, bool sample, e200_dec *out);
e200_dec_status e200_stat_min(const e200_dec *x, int n, e200_dec *out);
e200_dec_status e200_stat_max(const e200_dec *x, int n, e200_dec *out);
e200_dec_status e200_stat_median(const e200_dec *x, int n, e200_dec *out);
/* x weighted by w: Σwx / Σw, and the deviation about it (Σw - 1 below the
 * line for a sample, Σw for a population). */
e200_dec_status e200_stat_wmean(const e200_dec *x, const e200_dec *w, int n, e200_dec *out);
e200_dec_status e200_stat_gstdev(const e200_dec *x, const e200_dec *w, int n, bool sample,
                                 e200_dec *out);
/* Σxy, Σx², Σy² (x == y gives the squares). */
e200_dec_status e200_stat_sum_xy(const e200_dec *x, const e200_dec *y, int n, e200_dec *out);

typedef struct {
    e200_fit_model model;
    e200_dec corr;  /* of the pairs as the model straightens them */
    e200_dec slope; /* M */
    e200_dec b;     /* the intercept: B (for EXP and POWER, e to the straight line's) */
} e200_fit;

e200_dec_status e200_stat_fit(const e200_dec *x, const e200_dec *y, int n, e200_fit_model model,
                              e200_fit *out);
/* The curve's y at x, and its x at y. */
e200_dec_status e200_fit_y(const e200_fit *f, e200_dec x, e200_dec *y);
e200_dec_status e200_fit_x(const e200_fit *f, e200_dec y, e200_dec *x);

#ifdef __cplusplus
}
#endif

#endif
