/* Functions the libraries lack, built from their own decimal operations.
 *
 * Used by the decNumber and libmpdec backends for trigonometry, the
 * hyperbolic functions, expm1, log1p and the cube root (neither library has
 * them), and by every decimal backend for the functions in degrees.
 *
 * Where the backend can change its precision (set_work_prec), each function
 * works at the context's precision plus GUARD digits and rounds once to the
 * context at the end, so a result is within about one unit of the last
 * digit and nearly always correctly rounded. Where it cannot (Intel's fixed
 * formats), the degree functions reduce the angle exactly in decimal and
 * then call the backend's native function at its own precision. Where the
 * backend has a native sin, cos or atan, the wrapper calls it (at the
 * working precision) instead of summing a series.
 *
 * The ways in:
 *  - sin, cos, tan in radians: x = q (π/2) + r with π to w + exponent
 *    digits (from constants.h, up to 1050), r below π/4, then the Taylor
 *    series.
 *  - in degrees: x mod 360 and then mod 90, both exact in decimal, so
 *    sin 180° and cos 90° are exactly 0 and tan 90° has no value; what is
 *    left, g in (0, 90), is turned to radians as g or 90 - g below 45°.
 *  - atan: 1/x above 1, two halvings x/(1 + sqrt(1 + x²)), the series;
 *    asin through atan(x/sqrt((1-x)(1+x))), acos as 2 atan(sqrt((1-x)/(1+x))).
 *  - expm1 and log1p: series below 0.5 and 0.01, otherwise exp - 1 and
 *    ln(1 + x) with 1 + x formed exactly.
 *  - sinh, cosh, tanh through exp and expm1; cbrt as exp(ln x / 3) and a
 *    Newton step. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "constants.h"
#include "dm.h"

#define GUARD 10
#define T0 DM_USER_SLOTS

typedef struct {
    dm_ctx *c;
    const dm_backend *b;
    unsigned f;
    int w;   /* working precision */
    int ext; /* the backend can change precision */
    int p;   /* the precision last set */
} G;

static void prec(G *g, int p)
{
    g->p = p;
    if (g->ext) g->b->set_work_prec(g->c, p);
}
static void op2(G *g, dm_op op, int d, int a, int b) { g->f |= g->b->op(g->c, op, d, a, b); }
static void op1(G *g, dm_op op, int d, int a) { op2(g, op, d, a, a); }
static void K(G *g, int d, const char *s) { g->f |= g->b->parse(g->c, d, s); }
static void Ki(G *g, int d, long v)
{
    char t[32];
    snprintf(t, sizeof t, "%ld", v);
    K(g, d, t);
}
static int sgn(G *g, int s) { return g->b->sign(g->c, s); }
static long adj(G *g, int s) { return g->b->adjexp(g->c, s); }
static int cmp(G *g, int a, int b) { return g->b->compare(g->c, a, b); }
static long to_long(G *g, int s)
{
    char t[DM_TEXT_MAX];
    g->b->format(g->c, s, t, sizeof t);
    return strtol(t, NULL, 10);
}
static int tiny(G *g, int term, int sum)
{
    return sgn(g, term) == 0 || adj(g, term) < adj(g, sum) - g->w - 1;
}
/* π (or π/k) at the current precision: only the digits needed are parsed
 * (the whole 1050-digit string costs milliseconds on the ESP32-S3). */
static void pi_over(G *g, int d, int k, int t)
{
    char buf[DM_PI_DIGITS + 2];
    size_t n = (size_t)(g->ext ? g->p : g->c->prec) + 12;
    if (n > sizeof buf - 1) n = sizeof buf - 1;
    memcpy(buf, dm_pi_text, n);
    buf[n] = 0;
    K(g, d, buf);
    if (k != 1) {
        Ki(g, t, k);
        op2(g, DM_DIV, d, d, t);
    }
}

/* Round the working result to the context. Internal steps raise inexact
 * and underflow all the time; only real exceptions are kept from them, and
 * the result counts as inexact (the wrapper does not prove exactness). */
static unsigned finish(G *g, int dst, int r)
{
    unsigned keep = g->f & (DM_F_OVERFLOW | DM_F_DIVZERO | DM_F_INVALID | DM_F_DOMAIN);
    prec(g, g->c->prec);
    unsigned f = g->b->op(g->c, DM_COPY, dst, r, r);
    return keep | f | DM_F_INEXACT | DM_F_ROUNDED;
}

static unsigned nan_result(G *g, int dst, unsigned why)
{
    prec(g, g->c->prec);
    g->b->parse(g->c, dst, "NaN");
    return why;
}

/* sin r or cos r for |r| <= π/4, at the working precision. */
static void kernel(G *g, int want_cos, int dst, int r, int t)
{
    if (g->b->kind(want_cos ? DM_COS : DM_SIN) == DM_NATIVE) {
        op1(g, want_cos ? DM_COS : DM_SIN, dst, r);
        return;
    }
    int sum = t, term = t + 1, r2 = t + 2, k = t + 3;
    if (want_cos) {
        K(g, sum, "1");
        K(g, term, "1");
    } else {
        op1(g, DM_COPY, sum, r);
        op1(g, DM_COPY, term, r);
    }
    if (sgn(g, r) != 0) {
        op2(g, DM_MUL, r2, r, r);
        for (long n = want_cos ? 1 : 2; n < 2000; n += 2) {
            Ki(g, k, n * (n + 1));
            op2(g, DM_MUL, term, term, r2);
            op2(g, DM_DIV, term, term, k);
            op1(g, DM_NEG, term, term);
            op2(g, DM_ADD, sum, sum, term);
            if (tiny(g, term, sum)) break;
        }
    }
    op1(g, DM_COPY, dst, sum);
}

/* sin, cos or tan (which 0, 1, 2) of a quarter turn count n and the
 * values s, c of the remainder: tan is NaN-free here (c, s nonzero). */
static void assemble(G *g, int which, int n, int dst, int s, int c, int t)
{
    switch (which) {
    case 0:
        op1(g, DM_COPY, dst, (n & 1) ? c : s);
        if (n >= 2) op1(g, DM_NEG, dst, dst);
        break;
    case 1:
        op1(g, DM_COPY, dst, (n & 1) ? s : c);
        if (n == 1 || n == 2) op1(g, DM_NEG, dst, dst);
        break;
    default:
        if (n & 1) {
            op2(g, DM_DIV, t, c, s);
            op1(g, DM_NEG, dst, t);
        } else {
            op2(g, DM_DIV, dst, s, c);
        }
    }
}

static unsigned trig_rad(G *g, int which, int dst, int x)
{
    int t = T0;
    long e = adj(g, x);
    int wr = g->w + (e > 0 ? (int)e + 1 : 0);
    if (wr > DM_PI_DIGITS - 5 || wr > g->b->max_prec) return DM_F_UNSUPPORTED;
    int pi2 = t, q = t + 1, r = t + 2, n4 = t + 3, s = t + 4, c = t + 5;
    /* Reduce; when x lies near a multiple of π/2, r has leading zeros that
     * cost relative precision, so go again with that many more digits. */
    for (;;) {
        prec(g, wr);
        pi_over(g, pi2, 2, t + 6);
        op2(g, DM_DIV, q, x, pi2);
        op1(g, DM_RINT, q, q);
        op2(g, DM_MUL, r, q, pi2);
        op2(g, DM_SUB, r, x, r);
        long lost = sgn(g, r) == 0 ? g->w : -adj(g, r);
        int need = g->w + (e > 0 ? (int)e + 1 : 0) + (lost > 0 ? (int)lost : 0);
        if (need <= wr) break;
        if (need > DM_PI_DIGITS - 5 || need > g->b->max_prec) return DM_F_UNSUPPORTED;
        wr = need;
    }
    Ki(g, n4, 4);
    op2(g, DM_REM, n4, q, n4);
    int n = (int)(((to_long(g, n4) % 4) + 4) % 4);
    prec(g, g->w);
    op1(g, DM_COPY, r, r);
    /* sin needs s in even quadrants and c in odd ones, cos the other way. */
    int need_s = which == 2 || (which == 0) == !(n & 1);
    int need_c = which == 2 || (which == 1) == !(n & 1);
    if (need_s) kernel(g, 0, s, r, t + 6);
    if (need_c) kernel(g, 1, c, r, t + 6);
    assemble(g, which, n, t + 6, s, c, t + 7);
    return finish(g, dst, t + 6);
}

static unsigned trig_deg(G *g, int which, int dst, int x)
{
    int t = T0;
    long e = adj(g, x);
    int wr = g->w;
    if (e + 3 > wr) wr = (int)e + 3;
    if (g->ext && wr > g->b->max_prec) return DM_F_UNSUPPORTED;
    prec(g, wr);
    int k = t, r = t + 1, gg = t + 2, nn = t + 3, s = t + 4, c = t + 5, a = t + 6, rad = t + 7;
    /* sin and tan are odd, cos even: reduce |x| so that nothing is ever
     * added to a negative remainder (which a fixed precision cannot hold). */
    int neg = sgn(g, x) < 0;
    op1(g, DM_ABS, a, x);
    Ki(g, k, 360);
    op2(g, DM_REM, r, a, k);
    Ki(g, k, 90);
    op2(g, DM_REM, gg, r, k);
    op2(g, DM_SUB, nn, r, gg);
    op2(g, DM_DIV, nn, nn, k);
    int n = (int)to_long(g, nn);
    if (sgn(g, gg) < 0) {
        op2(g, DM_ADD, gg, gg, k);
        n -= 1;
    }
    n = ((n % 4) + 4) % 4;
    int flip = neg && which != 1;
    prec(g, g->w);
    if (sgn(g, gg) == 0) {
        static const char *const sv[4] = {"0", "1", "0", "-1"}, *const cv[4] = {"1", "0", "-1", "0"};
        if (which == 2 && (n & 1)) return nan_result(g, dst, DM_F_DOMAIN | DM_F_INVALID);
        if (which == 0) K(g, a, sv[n]);
        else if (which == 1) K(g, a, cv[n]);
        else K(g, a, "0");
        if (flip && sgn(g, a) != 0) op1(g, DM_NEG, a, a);
        prec(g, g->c->prec);
        op1(g, DM_COPY, dst, a);
        return g->f & ~(unsigned)(DM_F_ROUNDED | DM_F_INEXACT);
    }
    Ki(g, k, 45);
    int swap = cmp(g, gg, k) > 0;
    if (swap) {
        Ki(g, k, 90);
        op2(g, DM_SUB, a, k, gg);
    } else {
        op1(g, DM_COPY, a, gg);
    }
    pi_over(g, rad, 180, t + 8);
    op2(g, DM_MUL, rad, a, rad);
    kernel(g, 0, swap ? c : s, rad, t + 8);
    kernel(g, 1, swap ? s : c, rad, t + 8);
    assemble(g, which, n, t + 8, s, c, t + 9);
    if (flip) op1(g, DM_NEG, t + 8, t + 8);
    return finish(g, dst, t + 8);
}

/* atan x in radians at the working precision, x finite. */
static void atan_core(G *g, int dst, int x, int t)
{
    if (g->b->kind(DM_ATAN) == DM_NATIVE) {
        op1(g, DM_ATAN, dst, x);
        return;
    }
    int neg = sgn(g, x) < 0;
    int v = t, one = t + 1, h = t + 2, sum = t + 3, term = t + 4, v2 = t + 5, k = t + 6, q = t + 7;
    op1(g, DM_ABS, v, x);
    K(g, one, "1");
    int inv = cmp(g, v, one) > 0;
    if (inv) op2(g, DM_DIV, v, one, v);
    for (int i = 0; i < 2; i++) {
        op2(g, DM_MUL, h, v, v);
        op2(g, DM_ADD, h, h, one);
        op1(g, DM_SQRT, h, h);
        op2(g, DM_ADD, h, h, one);
        op2(g, DM_DIV, v, v, h);
    }
    op1(g, DM_COPY, sum, v);
    op1(g, DM_COPY, term, v);
    if (sgn(g, v) != 0) {
        op2(g, DM_MUL, v2, v, v);
        for (long n = 3; n < 4000; n += 2) {
            op2(g, DM_MUL, term, term, v2);
            op1(g, DM_NEG, term, term);
            Ki(g, k, n);
            op2(g, DM_DIV, q, term, k);
            op2(g, DM_ADD, sum, sum, q);
            if (tiny(g, q, sum)) break;
        }
    }
    Ki(g, k, 4);
    op2(g, DM_MUL, sum, sum, k);
    if (inv) {
        pi_over(g, h, 2, k);
        op2(g, DM_SUB, sum, h, sum);
    }
    if (neg) op1(g, DM_NEG, sum, sum);
    op1(g, DM_COPY, dst, sum);
}

/* asin (0), acos (1) or atan (2) in radians at the working precision;
 * returns 0 or domain flags. */
static unsigned inverse_rad(G *g, int which, int dst, int x, int t)
{
    if (g->b->kind(which == 0 ? DM_ASIN : which == 1 ? DM_ACOS : DM_ATAN) == DM_NATIVE) {
        unsigned f = g->b->op(g->c, which == 0 ? DM_ASIN : which == 1 ? DM_ACOS : DM_ATAN, dst, x, x);
        g->f |= f & ~(unsigned)(DM_F_INEXACT | DM_F_ROUNDED);
        return f & (DM_F_INVALID | DM_F_DOMAIN);
    }
    if (which == 2) {
        atan_core(g, dst, x, t);
        return 0;
    }
    int one = t, a = t + 1, b = t + 2;
    K(g, one, "1");
    op1(g, DM_ABS, a, x);
    int c1 = cmp(g, a, one);
    if (c1 > 0) return DM_F_DOMAIN | DM_F_INVALID;
    if (which == 0) {
        if (c1 == 0) {
            pi_over(g, dst, 2, a);
            if (sgn(g, x) < 0) op1(g, DM_NEG, dst, dst);
            return 0;
        }
        op2(g, DM_SUB, a, one, x);
        op2(g, DM_ADD, b, one, x);
        op2(g, DM_MUL, a, a, b);
        op1(g, DM_SQRT, a, a);
        op2(g, DM_DIV, a, x, a);
        atan_core(g, dst, a, t + 3);
        return 0;
    }
    op2(g, DM_ADD, b, one, x);
    if (sgn(g, b) == 0) {
        pi_over(g, dst, 1, a);
        return 0;
    }
    op2(g, DM_SUB, a, one, x);
    op2(g, DM_DIV, a, a, b);
    op1(g, DM_SQRT, a, a);
    atan_core(g, b, a, t + 3);
    K(g, a, "2");
    op2(g, DM_MUL, dst, b, a);
    return 0;
}

static unsigned inverse(G *g, int which, int deg, int dst, int x)
{
    int t = T0;
    prec(g, g->w);
    unsigned dom = inverse_rad(g, which, t, x, t + 1);
    if (dom) return nan_result(g, dst, dom);
    if (deg) {
        pi_over(g, t + 1, 1, t + 2);
        Ki(g, t + 2, 180);
        op2(g, DM_DIV, t + 1, t + 2, t + 1);
        op2(g, DM_MUL, t, t, t + 1);
    }
    return finish(g, dst, t);
}

/* expm1 at the working precision into dst. */
static void expm1_core(G *g, int dst, int x, int t)
{
    int sum = t, term = t + 1, k = t + 2, h = t + 3;
    op1(g, DM_ABS, h, x);
    K(g, k, "0.5");
    if (sgn(g, x) == 0) {
        op1(g, DM_COPY, dst, x);
        return;
    }
    if (cmp(g, h, k) < 0) {
        op1(g, DM_COPY, sum, x);
        op1(g, DM_COPY, term, x);
        for (long n = 2; n < 2000; n++) {
            Ki(g, k, n);
            op2(g, DM_MUL, term, term, x);
            op2(g, DM_DIV, term, term, k);
            op2(g, DM_ADD, sum, sum, term);
            if (tiny(g, term, sum)) break;
        }
        op1(g, DM_COPY, dst, sum);
        return;
    }
    op1(g, DM_EXP, sum, x);
    K(g, k, "1");
    op2(g, DM_SUB, dst, sum, k);
}

static unsigned log1p_g(G *g, int dst, int x)
{
    int t = T0, one = t, a = t + 1, sum = t + 2, term = t + 3, k = t + 4, q = t + 5;
    prec(g, g->w);
    K(g, one, "-1");
    int c = cmp(g, x, one);
    if (c < 0) return nan_result(g, dst, DM_F_DOMAIN | DM_F_INVALID);
    if (c == 0) {
        prec(g, g->c->prec);
        K(g, dst, "-Infinity");
        return DM_F_DIVZERO;
    }
    if (sgn(g, x) == 0) {
        prec(g, g->c->prec);
        op1(g, DM_COPY, dst, x);
        return 0;
    }
    op1(g, DM_ABS, a, x);
    K(g, k, "0.01");
    if (cmp(g, a, k) < 0) {
        op1(g, DM_COPY, sum, x);
        op1(g, DM_COPY, term, x);
        for (long n = 2; n < 4000; n++) {
            op2(g, DM_MUL, term, term, x);
            op1(g, DM_NEG, term, term);
            Ki(g, k, n);
            op2(g, DM_DIV, q, term, k);
            op2(g, DM_ADD, sum, sum, q);
            if (tiny(g, q, sum)) break;
        }
        return finish(g, dst, sum);
    }
    long e = adj(g, x);
    prec(g, g->w + (e < 0 ? (int)-e : 0) + 2);
    K(g, one, "1");
    op2(g, DM_ADD, a, one, x);
    prec(g, g->w);
    op1(g, DM_LN, sum, a);
    return finish(g, dst, sum);
}

static unsigned hyper(G *g, dm_op op, int dst, int x)
{
    int t = T0, a = t, e = t + 1, one = t + 2, two = t + 3, r = t + 4, k = t + 5;
    prec(g, g->w);
    int neg = sgn(g, x) < 0;
    op1(g, DM_ABS, a, x);
    K(g, one, "1");
    K(g, two, "2");
    if (op == DM_COSH) {
        op1(g, DM_EXP, e, a);
        op2(g, DM_DIV, r, one, e);
        op2(g, DM_ADD, r, e, r);
        op2(g, DM_DIV, r, r, two);
        return finish(g, dst, r);
    }
    if (op == DM_SINH) {
        if (cmp(g, a, one) < 0) {
            expm1_core(g, e, a, t + 6);
            op2(g, DM_ADD, k, e, one);
            op2(g, DM_DIV, r, e, k);
            op2(g, DM_ADD, r, e, r);
        } else {
            op1(g, DM_EXP, e, a);
            op2(g, DM_DIV, r, one, e);
            op2(g, DM_SUB, r, e, r);
        }
        op2(g, DM_DIV, r, r, two);
    } else {
        Ki(g, k, (long)(1.2 * (g->w + 2)) + 1);
        if (cmp(g, a, k) > 0) {
            K(g, r, "1");
        } else {
            op2(g, DM_MUL, k, a, two);
            expm1_core(g, e, k, t + 6);
            op2(g, DM_ADD, k, e, two);
            op2(g, DM_DIV, r, e, k);
        }
    }
    if (neg) op1(g, DM_NEG, r, r);
    return finish(g, dst, r);
}

static unsigned cbrt_g(G *g, int dst, int x)
{
    int t = T0, a = t, y = t + 1, k = t + 2, h = t + 3, d = t + 4;
    prec(g, g->w);
    if (sgn(g, x) == 0) {
        prec(g, g->c->prec);
        op1(g, DM_COPY, dst, x);
        return 0;
    }
    int neg = sgn(g, x) < 0;
    op1(g, DM_ABS, a, x);
    op1(g, DM_LN, y, a);
    Ki(g, k, 3);
    op2(g, DM_DIV, y, y, k);
    op1(g, DM_EXP, y, y);
    op2(g, DM_MUL, h, y, y);  /* y^2 */
    op2(g, DM_MUL, d, h, y);  /* y^3 */
    op2(g, DM_SUB, d, d, a);  /* y^3 - a */
    op2(g, DM_MUL, h, h, k);  /* 3 y^2 */
    op2(g, DM_DIV, d, d, h);
    op2(g, DM_SUB, y, y, d);
    if (neg) op1(g, DM_NEG, y, y);
    return finish(g, dst, y);
}

static unsigned atan2_g(G *g, int dst, int y, int x)
{
    int t = T0, r = t, p = t + 1;
    prec(g, g->w);
    int sx = sgn(g, x), sy = sgn(g, y);
    if (sx == 0) {
        if (sy == 0) {
            prec(g, g->c->prec);
            op1(g, DM_COPY, dst, y);
            return 0;
        }
        pi_over(g, r, 2, p);
        if (sy < 0) op1(g, DM_NEG, r, r);
        return finish(g, dst, r);
    }
    op2(g, DM_DIV, p, y, x);
    atan_core(g, r, p, t + 2);
    if (sx < 0) {
        pi_over(g, p, 1, t + 2);
        if (sy < 0) op2(g, DM_SUB, r, r, p);
        else op2(g, DM_ADD, r, r, p);
    }
    return finish(g, dst, r);
}

unsigned dm_generic_op(dm_ctx *c, dm_op op, int dst, int a, int b)
{
    G g = {c, c->b, 0, c->prec + GUARD, c->b->set_work_prec != NULL, c->prec};
    if (!g.ext) g.w = c->prec;
    if (c->b->is_special(c, a) || (dm_op_arity(op) == 2 && c->b->is_special(c, b))) {
        /* Infinities and NaNs: leave them to the native operation where one
         * exists, otherwise NaN. */
        return nan_result(&g, dst, DM_F_INVALID);
    }
    unsigned f;
    switch (op) {
    case DM_SIN: f = trig_rad(&g, 0, dst, a); break;
    case DM_COS: f = trig_rad(&g, 1, dst, a); break;
    case DM_TAN: f = trig_rad(&g, 2, dst, a); break;
    case DM_SIND: f = trig_deg(&g, 0, dst, a); break;
    case DM_COSD: f = trig_deg(&g, 1, dst, a); break;
    case DM_TAND: f = trig_deg(&g, 2, dst, a); break;
    case DM_ASIN: f = inverse(&g, 0, 0, dst, a); break;
    case DM_ACOS: f = inverse(&g, 1, 0, dst, a); break;
    case DM_ATAN: f = inverse(&g, 2, 0, dst, a); break;
    case DM_ASIND: f = inverse(&g, 0, 1, dst, a); break;
    case DM_ACOSD: f = inverse(&g, 1, 1, dst, a); break;
    case DM_ATAND: f = inverse(&g, 2, 1, dst, a); break;
    case DM_ATAN2: f = atan2_g(&g, dst, a, b); break;
    case DM_SINH:
    case DM_COSH:
    case DM_TANH: f = hyper(&g, op, dst, a); break;
    case DM_EXPM1:
        prec(&g, g.w);
        expm1_core(&g, T0, a, T0 + 1);
        f = finish(&g, dst, T0);
        break;
    case DM_LOG1P: f = log1p_g(&g, dst, a); break;
    case DM_CBRT: f = cbrt_g(&g, dst, a); break;
    default: f = DM_F_UNSUPPORTED;
    }
    prec(&g, c->prec);
    return f;
}
