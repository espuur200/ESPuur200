/* HP Calc's business applications on the calculator (calc.h): Business%,
 * TVM with its amortization and interest rate conversion, and Date
 * Arithmetic. The arithmetic of money and dates is in decmath.c. */
#include <string.h>

#include "calc_priv.h"
#include "e200/calc.h"

/* The key of a value that stores X when X is fresh: whether to store, and
 * from then on the next such key works out. */
static bool take_fresh(e200_calc *c)
{
    e200_calc_finish_(c);
    bool store = c->fresh;
    c->fresh = false;
    return store;
}

/* A value stored: the stack stays, and the next number typed pushes. */
static void stored(e200_calc *c)
{
    c->lift = true;
}

static e200_dec num(int64_t v)
{
    return e200_dec_from_int(v);
}

/* a op b, giving up at the first failure (a status with no result). */
#define TRY(expr)                              \
    do {                                       \
        e200_dec_status try_s = (expr);        \
        if (e200_dec_failed(try_s)) return try_s; \
    } while (0)

/* ---- Business% ------------------------------------------------------------- */

static const char *const bus_names[E200_BUS_VARS] = {
    "OLD", "NEW", "%CHG", "TOTAL", "PART", "%TOTAL", "COST", "PRICE", "MARKUP", "MARGIN",
};

const char *e200_calc_bus_name(e200_bus_var v)
{
    return (unsigned)v < E200_BUS_VARS ? bus_names[v] : "";
}

/* MARGIN from MARKUP (both in percent) and back: price = cost × (1 + u)
 * = cost / (1 - m). */
static e200_dec_status margin_of(e200_dec markup, e200_dec *out)
{
    e200_dec t;
    TRY(e200_dec_add(num(100), markup, &t));
    TRY(e200_dec_mul(markup, num(100), out));
    return e200_dec_div(*out, t, out);
}

static e200_dec_status markup_of(e200_dec margin, e200_dec *out)
{
    e200_dec t;
    TRY(e200_dec_sub(num(100), margin, &t));
    TRY(e200_dec_mul(margin, num(100), out));
    return e200_dec_div(*out, t, out);
}

/* `a` times (1 + p/100). */
static e200_dec_status grow(e200_dec a, e200_dec p, e200_dec *out)
{
    e200_dec f;
    TRY(e200_dec_div(p, num(100), &f));
    TRY(e200_dec_add(num(1), f, &f));
    return e200_dec_mul(a, f, out);
}

/* `a` divided by (1 + p/100). */
static e200_dec_status shrink(e200_dec a, e200_dec p, e200_dec *out)
{
    e200_dec f;
    TRY(e200_dec_div(p, num(100), &f));
    TRY(e200_dec_add(num(1), f, &f));
    return e200_dec_div(a, f, out);
}

/* (b - a) / a in percent. */
static e200_dec_status change(e200_dec a, e200_dec b, e200_dec *out)
{
    TRY(e200_dec_sub(b, a, out));
    TRY(e200_dec_div(*out, a, out));
    return e200_dec_mul(*out, num(100), out);
}

static e200_dec_status bus_work(e200_calc *c, e200_bus_var v, e200_dec *out)
{
    const e200_dec *b = c->bus;
    e200_dec t;
    switch (v) {
    case E200_BUS_OLD: return shrink(b[E200_BUS_NEW], b[E200_BUS_PCHG], out);
    case E200_BUS_NEW: return grow(b[E200_BUS_OLD], b[E200_BUS_PCHG], out);
    case E200_BUS_PCHG: return change(b[E200_BUS_OLD], b[E200_BUS_NEW], out);
    case E200_BUS_TOTAL:
        TRY(e200_dec_mul(b[E200_BUS_PART], num(100), &t));
        return e200_dec_div(t, b[E200_BUS_PTOTAL], out);
    case E200_BUS_PART:
        TRY(e200_dec_mul(b[E200_BUS_TOTAL], b[E200_BUS_PTOTAL], &t));
        return e200_dec_div(t, num(100), out);
    case E200_BUS_PTOTAL:
        TRY(e200_dec_mul(b[E200_BUS_PART], num(100), &t));
        return e200_dec_div(t, b[E200_BUS_TOTAL], out);
    case E200_BUS_COST: return shrink(b[E200_BUS_PRICE], b[E200_BUS_MARKUP], out);
    case E200_BUS_PRICE: return grow(b[E200_BUS_COST], b[E200_BUS_MARKUP], out);
    case E200_BUS_MARKUP: return change(b[E200_BUS_COST], b[E200_BUS_PRICE], out);
    default:
        TRY(e200_dec_sub(b[E200_BUS_PRICE], b[E200_BUS_COST], &t));
        TRY(e200_dec_div(t, b[E200_BUS_PRICE], &t));
        return e200_dec_mul(t, num(100), out);
    }
}

/* MARKUP and MARGIN are one ratio: setting either sets the other. */
static e200_dec_status bus_set(e200_calc *c, e200_bus_var v, e200_dec x)
{
    e200_dec other = e200_dec_zero;
    if (v == E200_BUS_MARKUP) TRY(margin_of(x, &other));
    if (v == E200_BUS_MARGIN) TRY(markup_of(x, &other));
    c->bus[v] = x;
    if (v == E200_BUS_MARKUP) c->bus[E200_BUS_MARGIN] = other;
    if (v == E200_BUS_MARGIN) c->bus[E200_BUS_MARKUP] = other;
    return E200_DEC_OK;
}

e200_dec_status e200_calc_bus_key(e200_calc *c, e200_bus_var v)
{
    if ((unsigned)v >= E200_BUS_VARS) return E200_DEC_BAD_INPUT;
    if (take_fresh(c)) {
        TRY(bus_set(c, v, c->x));
        stored(c);
        return E200_DEC_OK;
    }
    e200_dec r;
    e200_dec_status s = bus_work(c, v, &r);
    if (e200_dec_failed(s)) return s;
    TRY(bus_set(c, v, r));
    e200_calc_bring_(c, r);
    return s;
}

/* ---- TVM ------------------------------------------------------------------- */

static const char *const tvm_names[5] = {"N", "I%YR", "PV", "PMT", "FV"};

const char *e200_calc_tvm_name(e200_tvm_var v)
{
    return (unsigned)v < 5 ? tvm_names[v] : "";
}

static e200_tvm *tvm_of(e200_calc *c)
{
    return &c->tvm[c->tvm_case == 1 ? 1 : 0];
}

e200_dec_status e200_calc_tvm_key(e200_calc *c, e200_tvm_var v)
{
    if ((unsigned)v > E200_TVM_FV) return E200_DEC_BAD_INPUT;
    e200_tvm *t = tvm_of(c);
    if (take_fresh(c)) {
        t->v[v] = c->x;
        stored(c);
        return E200_DEC_OK;
    }
    e200_tvm work = *t;
    e200_dec_status s = e200_dec_tvm(&work, v);
    if (e200_dec_failed(s)) return s;
    t->v[v] = work.v[v];
    e200_calc_bring_(c, t->v[v]);
    return s;
}

e200_dec_status e200_calc_tvm_years(e200_calc *c)
{
    e200_calc_finish_(c);
    c->fresh = false;
    e200_tvm *t = tvm_of(c);
    e200_dec n;
    TRY(e200_dec_mul(c->x, t->pyr, &n));
    t->v[E200_TVM_N] = n;
    stored(c);
    return E200_DEC_OK;
}

/* Whether `p` is a whole number from 1 to 999. */
static bool good_pyr(e200_dec p)
{
    e200_dec lo = num(1), hi = num(999);
    return e200_dec_is_zero(e200_dec_fp(p)) && e200_dec_cmp(p, lo) >= 0 &&
           e200_dec_cmp(p, hi) <= 0;
}

e200_dec_status e200_calc_tvm_pyr(e200_calc *c, bool keep_eff)
{
    e200_tvm *t = tvm_of(c);
    if (!take_fresh(c)) {
        e200_calc_bring_(c, t->pyr);
        return E200_DEC_OK;
    }
    if (!good_pyr(c->x)) return E200_DEC_BAD_PYR;
    if (keep_eff) {
        e200_dec nom;
        TRY(e200_dec_rate_pyr(t->v[E200_TVM_I], E200_RATE_NOM, t->pyr, E200_RATE_NOM, c->x, &nom));
        t->v[E200_TVM_I] = nom;
    }
    t->pyr = c->x;
    stored(c);
    return E200_DEC_OK;
}

void e200_calc_tvm_toggle_begin(e200_calc *c)
{
    e200_calc_finish_(c);
    tvm_of(c)->begin = !tvm_of(c)->begin;
}

void e200_calc_tvm_case(e200_calc *c, int k)
{
    e200_calc_finish_(c);
    c->tvm_case = k == 1 ? 1 : 0;
}

void e200_calc_tvm_clear(e200_calc *c)
{
    e200_tvm *t = tvm_of(c);
    for (int k = 0; k < 5; k++) t->v[k] = e200_dec_zero;
    t->pyr = num(12);
    t->begin = false;
}

e200_dec_status e200_calc_rate_value(const e200_calc *c, e200_rate r, e200_dec *out)
{
    const e200_tvm *t = &c->tvm[c->tvm_case == 1 ? 1 : 0];
    if (r == E200_RATE_NOM) {
        *out = t->v[E200_TVM_I];
        return E200_DEC_OK;
    }
    return e200_dec_rate(t->v[E200_TVM_I], E200_RATE_NOM, r, t->pyr, out);
}

e200_dec_status e200_calc_rate_key(e200_calc *c, e200_rate r)
{
    e200_tvm *t = tvm_of(c);
    if (!take_fresh(c)) {
        e200_dec v;
        TRY(e200_calc_rate_value(c, r, &v));
        e200_calc_bring_(c, v);
        return E200_DEC_OK;
    }
    e200_dec nom = c->x;
    if (r != E200_RATE_NOM) TRY(e200_dec_rate(c->x, r, E200_RATE_NOM, t->pyr, &nom));
    t->v[E200_TVM_I] = nom;
    stored(c);
    return E200_DEC_OK;
}

/* ---- Amortization ---------------------------------------------------------- */

void e200_calc_amort_start(e200_calc *c)
{
    e200_tvm *t = tvm_of(c);
    e200_amort *a = &c->amort;
    memset(a, 0, sizeof *a);
    for (int k = 0; k < E200_AM_VARS; k++) a->v[k] = e200_dec_zero;
    a->v[E200_AM_I] = t->v[E200_TVM_I];
    a->v[E200_AM_PMT] = t->v[E200_TVM_PMT];
    a->v[E200_AM_BAL] = e200_calc_shown_(c, t->v[E200_TVM_PV]);
    a->v[E200_AM_N] = t->v[E200_TVM_N];
    a->v[E200_AM_FV] = t->v[E200_TVM_FV];
    a->per_group = 12;
    long p = 0;
    for (int k = 1; k <= 999; k++)
        if (e200_dec_cmp(t->pyr, num(k)) == 0) p = k;
    if (p > 0) a->per_group = p;
}

/* A whole number from 1 to `max` in X, or 0. */
static long count_in_x(const e200_calc *c, long max)
{
    e200_dec ip = e200_dec_ip(c->x);
    if (c->x.neg || e200_dec_cmp(ip, c->x) != 0) return 0;
    for (long k = 1; k <= max; k++)
        if (e200_dec_cmp(ip, num(k)) == 0) return k;
    return 0;
}

/* The most payments one GO takes, so that the screen keeps up. */
#define AMORT_MAX 9999

e200_dec_status e200_calc_amort_go(e200_calc *c, bool groups)
{
    e200_amort *a = &c->amort;
    e200_tvm *t = tvm_of(c);
    e200_calc_finish_(c);
    long count = 1, per = a->per_group;
    if (groups) {
        count = count_in_x(c, AMORT_MAX);
        if (count == 0) return E200_DEC_BAD_INPUT;
    } else if (c->fresh) {
        per = count_in_x(c, AMORT_MAX);
        if (per == 0) return E200_DEC_BAD_INPUT;
    } else {
        long p = 0;
        for (int k = 1; k <= 999; k++)
            if (e200_dec_cmp(t->pyr, num(k)) == 0) p = k;
        if (p > 0) per = p;
    }
    if (count * per > AMORT_MAX) return E200_DEC_BAD_INPUT;
    /* The number is used up, as the Guide has it: PMT' after "24 GO"
     * works the payment out. */
    c->fresh = false;
    /* The periodic rate, and the payment as it shows. */
    e200_dec r, pmt = e200_calc_shown_(c, a->v[E200_AM_PMT]);
    TRY(e200_dec_div(a->v[E200_AM_I], t->pyr, &r));
    TRY(e200_dec_div(r, num(100), &r));
    e200_dec bal = a->v[E200_AM_BAL], accum = a->v[E200_AM_ACCUM];
    e200_dec gint = e200_dec_zero, gprin = e200_dec_zero;
    long done = a->done;
    for (long g = 0; g < count; g++) {
        gint = gprin = e200_dec_zero;
        for (long k = 0; k < per; k++) {
            e200_dec in = e200_dec_zero, pr;
            if (!(t->begin && done == 0)) {
                TRY(e200_dec_mul(bal, r, &in));
                in = e200_calc_shown_(c, e200_dec_neg(in));
            }
            TRY(e200_dec_sub(pmt, in, &pr));
            TRY(e200_dec_add(bal, pr, &bal));
            TRY(e200_dec_add(gint, in, &gint));
            TRY(e200_dec_add(gprin, pr, &gprin));
            done++;
        }
        TRY(e200_dec_add(accum, gint, &accum));
    }
    a->v[E200_AM_BAL] = bal;
    a->v[E200_AM_ACCUM] = accum;
    a->v[E200_AM_INT] = gint;
    a->v[E200_AM_PRIN] = gprin;
    a->done = done;
    a->group += count;
    a->per_group = per;
    e200_dec left;
    TRY(e200_dec_sub(t->v[E200_TVM_N], num(done), &left));
    a->v[E200_AM_N] = left;
    return E200_DEC_OK;
}

/* The adjustment's values as a TVM problem: N', I%YR', BAL, PMT', FV'. */
static e200_tvm adjust_problem(const e200_calc *c)
{
    const e200_amort *a = &c->amort;
    const e200_tvm *t = &c->tvm[c->tvm_case == 1 ? 1 : 0];
    e200_tvm p = *t;
    p.v[E200_TVM_N] = a->v[E200_AM_N];
    p.v[E200_TVM_I] = a->v[E200_AM_I];
    p.v[E200_TVM_PV] = a->v[E200_AM_BAL];
    p.v[E200_TVM_PMT] = a->v[E200_AM_PMT];
    p.v[E200_TVM_FV] = a->v[E200_AM_FV];
    return p;
}

static const e200_tvm_var adjust_as[E200_AM_VARS] = {
    E200_TVM_I, E200_TVM_PMT, E200_TVM_PV, E200_TVM_N, E200_TVM_N, E200_TVM_N, E200_TVM_N,
    E200_TVM_FV,
};

e200_dec_status e200_calc_adjust_key(e200_calc *c, e200_amort_var v)
{
    e200_amort *a = &c->amort;
    if (v == E200_AM_INT || v == E200_AM_ACCUM || v == E200_AM_PRIN ||
        (unsigned)v >= E200_AM_VARS)
        return E200_DEC_BAD_INPUT;
    if (take_fresh(c)) {
        a->v[v] = c->x;
        stored(c);
        return E200_DEC_OK;
    }
    e200_tvm p = adjust_problem(c);
    e200_tvm_var w = adjust_as[v];
    TRY(e200_dec_tvm(&p, w));
    a->v[v] = p.v[w];
    e200_calc_bring_(c, a->v[v]);
    return E200_DEC_OK;
}

e200_dec_status e200_calc_amort_key(e200_calc *c, e200_amort_var v)
{
    e200_amort *a = &c->amort;
    if ((unsigned)v >= E200_AM_VARS) return E200_DEC_BAD_INPUT;
    if (v == E200_AM_PMT) {
        if (take_fresh(c)) {
            a->v[v] = c->x;
            stored(c);
            return E200_DEC_OK;
        }
        /* The payment that pays off BAL over the periods left. */
        e200_tvm p = adjust_problem(c);
        TRY(e200_dec_tvm(&p, E200_TVM_PMT));
        a->v[v] = p.v[E200_TVM_PMT];
        e200_calc_bring_(c, a->v[v]);
        return E200_DEC_OK;
    }
    if (v == E200_AM_I && take_fresh(c)) {
        a->v[v] = c->x;
        stored(c);
        return E200_DEC_OK;
    }
    e200_calc_finish_(c);
    c->fresh = false;
    e200_calc_bring_(c, a->v[v]);
    return E200_DEC_OK;
}

/* ---- Dates ----------------------------------------------------------------- */

e200_dec_status e200_calc_date_value(const e200_calc *c, e200_date_var v, e200_dec *out)
{
    switch (v) {
    case E200_D360: return e200_dec_date_diff(c->date[0], c->date[1], 2, out);
    case E200_D365: return e200_dec_date_diff(c->date[0], c->date[1], 1, out);
    case E200_DATE1:
    case E200_DATE2:
    case E200_DDAYS: *out = c->date[v]; return E200_DEC_OK;
    }
    return E200_DEC_BAD_INPUT;
}

e200_dec_status e200_calc_date_key(e200_calc *c, e200_date_var v)
{
    e200_dec r;
    if (v == E200_D360 || v == E200_D365) {
        e200_calc_finish_(c);
        c->fresh = false;
        TRY(e200_calc_date_value(c, v, &r));
        e200_calc_bring_(c, r);
        return E200_DEC_OK;
    }
    if ((unsigned)v > E200_DDAYS) return E200_DEC_BAD_INPUT;
    if (take_fresh(c)) {
        int y, m, d;
        if (v != E200_DDAYS && !e200_dec_date_split(c->x, &y, &m, &d)) return E200_DEC_BAD_DATE;
        c->date[v] = v == E200_DDAYS ? e200_dec_ip(c->x) : c->x;
        stored(c);
        return E200_DEC_OK;
    }
    switch (v) {
    case E200_DATE1: TRY(e200_dec_date_add(c->date[1], e200_dec_neg(c->date[2]), &r)); break;
    case E200_DATE2: TRY(e200_dec_date_add(c->date[0], c->date[2], &r)); break;
    default: TRY(e200_dec_date_diff(c->date[0], c->date[1], 0, &r)); break;
    }
    c->date[v] = r;
    e200_calc_bring_(c, r);
    return E200_DEC_OK;
}

void e200_calc_date_today(e200_calc *c, e200_dec today)
{
    e200_calc_finish_(c);
    c->fresh = true; /* as a number keyed in: DATE1 or DATE2 next stores it */
    e200_calc_bring_(c, today);
}

void e200_calc_date_clear(e200_calc *c, e200_dec today)
{
    c->date[0] = c->date[1] = today;
    c->date[2] = e200_dec_zero;
}

bool e200_calc_clear_data(e200_calc *c, e200_dec today)
{
    switch (c->screen) {
    case E200_CALC_BUS:
        for (int k = 0; k < E200_BUS_VARS; k++) c->bus[k] = e200_dec_zero;
        return true;
    case E200_CALC_TVM:
        e200_calc_tvm_clear(c);
        if (c->tvm_view == E200_TVM_AMORT || c->tvm_view == E200_TVM_ADJUST)
            e200_calc_amort_start(c);
        return true;
    case E200_CALC_DATE: e200_calc_date_clear(c, today); return true;
    default: return false;
    }
}
