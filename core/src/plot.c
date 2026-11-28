/* The Solver's function plotting without a screen (plot.h). */
#include "e200/plot.h"

#include <stdio.h>
#include <string.h>

static e200_dec num(int64_t v)
{
    return e200_dec_from_int(v);
}

void e200_plot_reset(e200_plot_conds *p)
{
    p->xmin = num(-5);
    p->xmax = num(5);
    p->ymin = num(-3);
    p->ymax = num(3);
    p->res = 112;
    p->xvar[0] = '\0';
}

int e200_plot_lone(const e200_eq *eq)
{
    return e200_eq_lone_left(eq);
}

int e200_plot_xvar(const e200_eq *eq, const char *name)
{
    int n = e200_eq_var_count(eq);
    for (int i = 0; name && name[0] && i < n; i++)
        if (strcmp(e200_eq_var_name(eq, i), name) == 0 && !e200_eq_var_hidden(eq, i)) return i;
    int lone = e200_eq_lone_left(eq);
    for (int i = 0; i < n; i++)
        if (i != lone && !e200_eq_var_hidden(eq, i)) return i;
    return n > 0 ? 0 : -1;
}

bool e200_plot_value(const e200_plot_fn *f, e200_dec x, e200_dec *y)
{
    return f->value && f->value(f->ctx, x, y);
}

bool e200_plot_eq_value(void *ctx, e200_dec x, e200_dec *y)
{
    const e200_plot_eq *f = ctx;
    if (!f->eq || f->xvar < 0) return false;
    f->vals[f->xvar] = x;
    e200_dec l, r;
    if (e200_dec_failed(e200_eq_eval(f->eq, f->vals, &f->env, &l, &r))) return false;
    if (f->lone >= 0) {
        *y = r;
        return true;
    }
    return !e200_dec_failed(e200_dec_sub(l, r, y));
}

e200_dec e200_plot_part(e200_dec lo, e200_dec hi, int parts)
{
    e200_dec d, r = e200_dec_zero;
    e200_dec_sub(hi, lo, &d);
    e200_dec_div(d, num(parts > 0 ? parts : 1), &r);
    return r;
}

e200_dec e200_plot_x(const e200_plot_conds *p, int i)
{
    if (i >= p->res) return p->xmax; /* the last exactly */
    e200_dec d, t, x;
    e200_dec_sub(p->xmax, p->xmin, &d);
    e200_dec_mul(d, num(i), &t);
    e200_dec_div(t, num(p->res), &t);
    e200_dec_add(p->xmin, t, &x);
    return x;
}

bool e200_plot_valid(const e200_plot_conds *p)
{
    return e200_dec_cmp(p->xmin, p->xmax) < 0 && e200_dec_cmp(p->ymin, p->ymax) < 0;
}

bool e200_plot_autoscale(e200_plot_conds *p, const e200_plot_fn *f)
{
    bool any = false;
    e200_dec lo = e200_dec_zero, hi = e200_dec_zero;
    for (int i = 0; i <= p->res; i++) {
        e200_dec y;
        if (!e200_plot_value(f, e200_plot_x(p, i), &y)) continue;
        if (!any || e200_dec_cmp(y, lo) < 0) lo = y;
        if (!any || e200_dec_cmp(y, hi) > 0) hi = y;
        any = true;
    }
    if (!any) return false;
    e200_dec spare;
    if (e200_dec_cmp(lo, hi) == 0) {
        /* A level line: a tenth of its size about it, or 1 about 0. */
        spare = e200_dec_is_zero(lo) ? num(1) : e200_dec_abs(lo);
        e200_dec_div(spare, num(10), &spare);
    } else {
        spare = e200_plot_part(lo, hi, 20);
    }
    e200_dec_sub(lo, spare, &p->ymin);
    e200_dec_add(hi, spare, &p->ymax);
    return true;
}

/* lo and hi about c with their range times (or over) 5. */
static void scale(e200_dec *lo, e200_dec *hi, e200_dec c, bool in)
{
    e200_dec half = e200_plot_part(*lo, *hi, 2);
    if (in) e200_dec_div(half, num(5), &half);
    else e200_dec_mul(half, num(5), &half);
    e200_dec a, b;
    e200_dec_sub(c, half, &a);
    e200_dec_add(c, half, &b);
    if (e200_dec_cmp(a, b) < 0) {
        *lo = a;
        *hi = b;
    }
}

void e200_plot_zoom(e200_plot_conds *p, e200_dec cx, e200_dec cy, bool in, bool across, bool up)
{
    if (across) scale(&p->xmin, &p->xmax, cx, in);
    if (up) scale(&p->ymin, &p->ymax, cy, in);
}

static void about(e200_dec *lo, e200_dec *hi, e200_dec c)
{
    e200_dec half = e200_plot_part(*lo, *hi, 2), a, b;
    e200_dec_sub(c, half, &a);
    e200_dec_add(c, half, &b);
    if (e200_dec_cmp(a, b) < 0) {
        *lo = a;
        *hi = b;
    }
}

void e200_plot_center(e200_plot_conds *p, e200_dec cx, e200_dec cy)
{
    about(&p->xmin, &p->xmax, cx);
    about(&p->ymin, &p->ymax, cy);
}

static void shift(e200_dec *lo, e200_dec *hi, int dir)
{
    if (dir == 0) return;
    e200_dec q = e200_plot_part(*lo, *hi, 4), a, b;
    if (dir < 0) q = e200_dec_neg(q);
    e200_dec_add(*lo, q, &a);
    e200_dec_add(*hi, q, &b);
    if (e200_dec_cmp(a, b) < 0) {
        *lo = a;
        *hi = b;
    }
}

void e200_plot_pan(e200_plot_conds *p, int dx, int dy)
{
    shift(&p->xmin, &p->xmax, dx);
    shift(&p->ymin, &p->ymax, dy);
}

/* A whole number as a long, held to ±100000. */
static long to_long(e200_dec v)
{
    e200_dec r;
    if (e200_dec_failed(e200_dec_round_places(v, 0, &r)) || e200_dec_is_zero(r)) return 0;
    if (r.exp > 5) return r.neg ? -100000 : 100000;
    uint64_t c = r.coef;
    for (int i = 0; i < E200_DEC_DIGITS - 1 - r.exp; i++) c /= 10;
    long n = (long)c;
    if (n > 100000) n = 100000;
    return r.neg ? -n : n;
}

long e200_plot_pixel(e200_dec v, e200_dec lo, e200_dec hi, int pixels)
{
    e200_dec d, r, t;
    if (pixels < 2 || e200_dec_sub(hi, lo, &r) != E200_DEC_OK || e200_dec_is_zero(r)) return 0;
    if (e200_dec_sub(v, lo, &d) != E200_DEC_OK) return v.neg ? -100000 : 100000;
    e200_dec_mul(d, num(pixels - 1), &t);
    if (e200_dec_failed(e200_dec_div(t, r, &t))) return 0;
    return to_long(t);
}

e200_dec e200_plot_tick_step(e200_dec lo, e200_dec hi, int ticks)
{
    e200_dec raw = e200_plot_part(lo, hi, ticks > 0 ? ticks : 1);
    if (e200_dec_is_zero(raw)) return num(1);
    raw = e200_dec_abs(raw);
    /* raw is d.ddd × 10^exp: the step is 1, 2, 5 or 10 times 10^exp. */
    uint64_t lead = raw.coef / 100000000000ULL; /* its first digit */
    bool more = raw.coef % 100000000000ULL != 0;
    long e = raw.exp - (E200_DEC_DIGITS - 1);
    uint64_t m;
    if (lead == 1 && !more) m = 1;
    else if (lead < 2 || (lead == 2 && !more)) m = 2;
    else if (lead < 5 || (lead == 5 && !more)) m = 5;
    else m = 10;
    e200_dec step;
    e200_dec_make(false, m * 100000000000ULL, e, &step);
    return step;
}

e200_dec e200_plot_first_tick(e200_dec lo, e200_dec step)
{
    e200_dec q, ip, t;
    if (e200_dec_failed(e200_dec_div(lo, step, &q))) return lo;
    ip = e200_dec_ip(q);
    /* Up to the next whole number when lo is above a multiple. */
    if (!q.neg && !e200_dec_is_zero(e200_dec_fp(q))) e200_dec_add(ip, num(1), &ip);
    e200_dec_mul(ip, step, &t);
    return t;
}
