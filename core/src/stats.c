/* HP Calc's List Stat arithmetic (stats.h). A column's deviations are
 * taken about its mean (two passes), so that large numbers close together
 * keep their digits; curves come from the sums, as the 200LX's. */
#include "e200/stats.h"

#include <stdlib.h>
#include <string.h>

#define TRY(expr)                                     \
    do {                                              \
        e200_dec_status try_s = (expr);               \
        if (e200_dec_failed(try_s)) return try_s;     \
    } while (0)

static e200_dec num(int64_t v)
{
    return e200_dec_from_int(v);
}

e200_dec_status e200_stat_sum(const e200_dec *x, int n, e200_dec *out)
{
    e200_dec s = e200_dec_zero;
    for (int i = 0; i < n; i++) TRY(e200_dec_add(s, x[i], &s));
    *out = s;
    return E200_DEC_OK;
}

e200_dec_status e200_stat_mean(const e200_dec *x, int n, e200_dec *out)
{
    if (n < 1) return E200_DEC_NO_DATA;
    e200_dec s;
    TRY(e200_stat_sum(x, n, &s));
    return e200_dec_div(s, num(n), out);
}

/* Σw(x - m)², with w 1 when NULL. */
static e200_dec_status squares(const e200_dec *x, const e200_dec *w, int n, e200_dec m,
                               e200_dec *out)
{
    e200_dec s = e200_dec_zero, d;
    for (int i = 0; i < n; i++) {
        TRY(e200_dec_sub(x[i], m, &d));
        TRY(e200_dec_mul(d, d, &d));
        if (w) TRY(e200_dec_mul(d, w[i], &d));
        TRY(e200_dec_add(s, d, &s));
    }
    *out = s;
    return E200_DEC_OK;
}

e200_dec_status e200_stat_stdev(const e200_dec *x, int n, bool sample, e200_dec *out)
{
    if (n < (sample ? 2 : 1)) return E200_DEC_NO_DATA;
    e200_dec m, s;
    TRY(e200_stat_mean(x, n, &m));
    TRY(squares(x, NULL, n, m, &s));
    TRY(e200_dec_div(s, num(sample ? n - 1 : n), &s));
    return e200_dec_sqrt(s, out);
}

e200_dec_status e200_stat_min(const e200_dec *x, int n, e200_dec *out)
{
    if (n < 1) return E200_DEC_NO_DATA;
    e200_dec m = x[0];
    for (int i = 1; i < n; i++)
        if (e200_dec_cmp(x[i], m) < 0) m = x[i];
    *out = m;
    return E200_DEC_OK;
}

e200_dec_status e200_stat_max(const e200_dec *x, int n, e200_dec *out)
{
    if (n < 1) return E200_DEC_NO_DATA;
    e200_dec m = x[0];
    for (int i = 1; i < n; i++)
        if (e200_dec_cmp(x[i], m) > 0) m = x[i];
    *out = m;
    return E200_DEC_OK;
}

static int by_value(const void *a, const void *b)
{
    return e200_dec_cmp(*(const e200_dec *)a, *(const e200_dec *)b);
}

e200_dec_status e200_stat_median(const e200_dec *x, int n, e200_dec *out)
{
    if (n < 1) return E200_DEC_NO_DATA;
    e200_dec *s = malloc((size_t)n * sizeof *s);
    if (!s) return E200_DEC_NO_DATA;
    memcpy(s, x, (size_t)n * sizeof *s);
    qsort(s, (size_t)n, sizeof *s, by_value);
    e200_dec_status st = E200_DEC_OK;
    if (n % 2) {
        *out = s[n / 2];
    } else {
        e200_dec t;
        st = e200_dec_add(s[n / 2 - 1], s[n / 2], &t);
        if (!e200_dec_failed(st)) st = e200_dec_div(t, num(2), out);
    }
    free(s);
    return st;
}

e200_dec_status e200_stat_wmean(const e200_dec *x, const e200_dec *w, int n, e200_dec *out)
{
    if (n < 1) return E200_DEC_NO_DATA;
    e200_dec sw, swx;
    TRY(e200_stat_sum(w, n, &sw));
    TRY(e200_stat_sum_xy(x, w, n, &swx));
    if (e200_dec_is_zero(sw)) return E200_DEC_NO_DATA;
    return e200_dec_div(swx, sw, out);
}

e200_dec_status e200_stat_gstdev(const e200_dec *x, const e200_dec *w, int n, bool sample,
                                 e200_dec *out)
{
    e200_dec m, sw, s;
    TRY(e200_stat_wmean(x, w, n, &m));
    TRY(e200_stat_sum(w, n, &sw));
    if (sample) TRY(e200_dec_sub(sw, num(1), &sw));
    if (sw.neg || e200_dec_is_zero(sw)) return E200_DEC_NO_DATA;
    TRY(squares(x, w, n, m, &s));
    TRY(e200_dec_div(s, sw, &s));
    return e200_dec_sqrt(s, out);
}

e200_dec_status e200_stat_sum_xy(const e200_dec *x, const e200_dec *y, int n, e200_dec *out)
{
    e200_dec s = e200_dec_zero, p;
    for (int i = 0; i < n; i++) {
        TRY(e200_dec_mul(x[i], y[i], &p));
        TRY(e200_dec_add(s, p, &s));
    }
    *out = s;
    return E200_DEC_OK;
}

/* ---- Curves ------------------------------------------------------------------ */

static bool logs_x(e200_fit_model m)
{
    return m == E200_FIT_LOG || m == E200_FIT_POWER;
}

static bool logs_y(e200_fit_model m)
{
    return m == E200_FIT_EXP || m == E200_FIT_POWER;
}

e200_dec_status e200_stat_fit(const e200_dec *x, const e200_dec *y, int n, e200_fit_model model,
                              e200_fit *out)
{
    if (n < 2) return E200_DEC_NO_DATA;
    e200_dec *u = malloc((size_t)n * 2 * sizeof *u);
    if (!u) return E200_DEC_NO_DATA;
    e200_dec *v = u + n;
    e200_dec_status st = E200_DEC_OK;
    for (int i = 0; i < n && !e200_dec_failed(st); i++) {
        u[i] = x[i];
        v[i] = y[i];
        if (logs_x(model)) st = e200_dec_ln(x[i], &u[i]);
        if (!e200_dec_failed(st) && logs_y(model)) st = e200_dec_ln(y[i], &v[i]);
    }
    /* From the sums, as the 200LX's statistics registers hold them:
     * exact for whole numbers, where centring on a mean like 3.333...
     * would round. */
    e200_dec su, sv, suu, svv, suv, nn = num(n), t, a1, a2, sxx, syy, sxy;
    if (!e200_dec_failed(st)) st = e200_stat_sum(u, n, &su);
    if (!e200_dec_failed(st)) st = e200_stat_sum(v, n, &sv);
    if (!e200_dec_failed(st)) st = e200_stat_sum_xy(u, u, n, &suu);
    if (!e200_dec_failed(st)) st = e200_stat_sum_xy(v, v, n, &svv);
    if (!e200_dec_failed(st)) st = e200_stat_sum_xy(u, v, n, &suv);
    free(u);
    if (e200_dec_failed(st)) return st;
    /* n Σuu - (Σu)², and so on. */
    TRY(e200_dec_mul(nn, suu, &a1));
    TRY(e200_dec_mul(su, su, &a2));
    TRY(e200_dec_sub(a1, a2, &sxx));
    TRY(e200_dec_mul(nn, svv, &a1));
    TRY(e200_dec_mul(sv, sv, &a2));
    TRY(e200_dec_sub(a1, a2, &syy));
    TRY(e200_dec_mul(nn, suv, &a1));
    TRY(e200_dec_mul(su, sv, &a2));
    TRY(e200_dec_sub(a1, a2, &sxy));
    if (e200_dec_is_zero(sxx) || sxx.neg) return E200_DEC_NO_DATA; /* every x the same */
    out->model = model;
    TRY(e200_dec_div(sxy, sxx, &out->slope));
    TRY(e200_dec_mul(out->slope, su, &t));
    TRY(e200_dec_sub(sv, t, &t));
    TRY(e200_dec_div(t, nn, &out->b));
    if (logs_y(model)) TRY(e200_dec_exp(out->b, &out->b));
    if (e200_dec_is_zero(syy) || syy.neg) {
        out->corr = e200_dec_zero; /* every y the same: no spread to explain */
    } else {
        TRY(e200_dec_mul(sxx, syy, &t));
        TRY(e200_dec_sqrt(t, &t));
        TRY(e200_dec_div(sxy, t, &out->corr));
    }
    return E200_DEC_OK;
}

e200_dec_status e200_fit_y(const e200_fit *f, e200_dec x, e200_dec *y)
{
    e200_dec t;
    switch (f->model) {
    case E200_FIT_LOG: TRY(e200_dec_ln(x, &x)); /* fall through */
    case E200_FIT_LINEAR:
        TRY(e200_dec_mul(f->slope, x, &t));
        return e200_dec_add(f->b, t, y);
    case E200_FIT_EXP:
        TRY(e200_dec_mul(f->slope, x, &t));
        TRY(e200_dec_exp(t, &t));
        return e200_dec_mul(f->b, t, y);
    default:
        TRY(e200_dec_pow(x, f->slope, &t));
        return e200_dec_mul(f->b, t, y);
    }
}

e200_dec_status e200_fit_x(const e200_fit *f, e200_dec y, e200_dec *x)
{
    e200_dec t;
    switch (f->model) {
    case E200_FIT_LINEAR:
    case E200_FIT_LOG:
        TRY(e200_dec_sub(y, f->b, &t));
        TRY(e200_dec_div(t, f->slope, &t));
        if (f->model == E200_FIT_LINEAR) {
            *x = t;
            return E200_DEC_OK;
        }
        return e200_dec_exp(t, x);
    case E200_FIT_EXP:
        TRY(e200_dec_div(y, f->b, &t));
        TRY(e200_dec_ln(t, &t));
        return e200_dec_div(t, f->slope, x);
    default:
        TRY(e200_dec_div(y, f->b, &t));
        TRY(e200_dec_div(num(1), f->slope, x));
        return e200_dec_pow(t, *x, x);
    }
}
