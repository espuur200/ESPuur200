/* libmpdec 4.0.1 (mpdecimal), arbitrary precision, the library behind
 * CPython's decimal module.
 *
 * Native: arithmetic, power, square root, exp, ln, log10 (correctly
 * rounded with allcr, which is on), remainder, to-integral, quantize,
 * compare. Wrapper (generic.c): cbrt, expm1, log1p, trigonometric and
 * hyperbolic functions, the degree functions. Numbers live on the heap
 * and grow as needed. */
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>

#include "dm.h"
#include "mpdecimal.h"

typedef struct {
    mpd_context_t ctx;
    mpd_t *n[DM_SLOTS];
    mpd_t *k; /* scratch */
} S;

#define ST(c) ((S *)(c)->state)

static const int rmap[DM_R_COUNT] = {
    MPD_ROUND_HALF_EVEN, MPD_ROUND_HALF_UP, MPD_ROUND_HALF_DOWN, MPD_ROUND_DOWN,
    MPD_ROUND_CEILING,   MPD_ROUND_FLOOR,   MPD_ROUND_UP,
};

static unsigned flags(uint32_t st)
{
    unsigned f = 0;
    if (st & MPD_Inexact) f |= DM_F_INEXACT;
    if (st & MPD_Rounded) f |= DM_F_ROUNDED;
    if (st & MPD_Overflow) f |= DM_F_OVERFLOW;
    if (st & MPD_Underflow) f |= DM_F_UNDERFLOW;
    if (st & MPD_Subnormal) f |= DM_F_SUBNORMAL;
    if (st & MPD_Division_by_zero) f |= DM_F_DIVZERO;
    if (st & (MPD_Invalid_operation | MPD_Division_impossible | MPD_Division_undefined |
              MPD_Conversion_syntax | MPD_Invalid_context | MPD_Malloc_error))
        f |= DM_F_INVALID;
    if (st & MPD_Clamped) f |= DM_F_CLAMPED;
    return f;
}

static void mp_close(dm_ctx *c)
{
    S *s = ST(c);
    if (!s) return;
    for (int i = 0; i < DM_SLOTS; i++)
        if (s->n[i]) mpd_del(s->n[i]);
    if (s->k) mpd_del(s->k);
    free(s);
    c->state = NULL;
}

static int mp_open(dm_ctx *c)
{
    S *s = calloc(1, sizeof *s);
    if (!s) return -1;
    c->state = s;
    mpd_defaultcontext(&s->ctx);
    s->ctx.traps = 0;
    s->ctx.prec = c->prec;
    s->ctx.round = rmap[c->round];
    long emax, emin;
    int clamp;
    dm_default_range(c->prec, &emax, &emin, &clamp);
    s->ctx.emax = emax;
    s->ctx.emin = emin;
    s->ctx.clamp = clamp;
    s->ctx.allcr = 1;
    s->k = mpd_qnew();
    if (!s->k) {
        mp_close(c);
        return -1;
    }
    for (int i = 0; i < DM_SLOTS; i++) {
        s->n[i] = mpd_qnew();
        if (!s->n[i]) {
            mp_close(c);
            return -1;
        }
        uint32_t st = 0;
        mpd_qset_i32(s->n[i], 0, &s->ctx, &st);
    }
    return 0;
}

static int mp_range(dm_ctx *c, long emax, long emin, int clamp)
{
    ST(c)->ctx.emax = emax;
    ST(c)->ctx.emin = emin;
    ST(c)->ctx.clamp = clamp;
    return 0;
}

static unsigned mp_parse(dm_ctx *c, int slot, const char *t)
{
    uint32_t st = 0;
    mpd_qset_string(ST(c)->n[slot], t, &ST(c)->ctx, &st);
    return flags(st);
}

static void mp_format(dm_ctx *c, int slot, char *out, size_t cap)
{
    char *t = mpd_to_sci(ST(c)->n[slot], 1);
    snprintf(out, cap, "%s", t ? t : "?");
    mpd_free(t);
}

static void set_work_prec(dm_ctx *c, int p) { ST(c)->ctx.prec = p; }

static unsigned mp_op(dm_ctx *c, dm_op op, int dst, int a, int b)
{
    S *s = ST(c);
    mpd_t *r = s->n[dst], *x = s->n[a], *y = s->n[b];
    mpd_context_t *ctx = &s->ctx;
    uint32_t st = 0;
    int saved = ctx->round;
    mpd_t *k = s->k;
    switch (op) {
    case DM_ADD: mpd_qadd(r, x, y, ctx, &st); break;
    case DM_SUB: mpd_qsub(r, x, y, ctx, &st); break;
    case DM_MUL: mpd_qmul(r, x, y, ctx, &st); break;
    case DM_DIV: mpd_qdiv(r, x, y, ctx, &st); break;
    case DM_POW: mpd_qpow(r, x, y, ctx, &st); break;
    case DM_REM: mpd_qrem(r, x, y, ctx, &st); break;
    case DM_COPY:
        if (mpd_iszero(x)) mpd_qcopy(r, x, &st);
        else mpd_qplus(r, x, ctx, &st);
        break;
    case DM_NEG: mpd_qcopy_negate(r, x, &st); break;
    case DM_ABS: mpd_qcopy_abs(r, x, &st); break;
    case DM_INV:
        mpd_qset_i32(k, 1, ctx, &st);
        mpd_qdiv(r, k, x, ctx, &st);
        break;
    case DM_SQ: mpd_qmul(r, x, x, ctx, &st); break;
    case DM_SQRT: mpd_qsqrt(r, x, ctx, &st); break;
    case DM_EXP: mpd_qexp(r, x, ctx, &st); break;
    case DM_EXP10:
        mpd_qset_i32(k, 10, ctx, &st);
        mpd_qpow(r, k, x, ctx, &st);
        break;
    case DM_LN: mpd_qln(r, x, ctx, &st); break;
    case DM_LOG10: mpd_qlog10(r, x, ctx, &st); break;
    case DM_FLOOR: mpd_qfloor(r, x, ctx, &st); break;
    case DM_CEIL: mpd_qceil(r, x, ctx, &st); break;
    case DM_TRUNC: mpd_qtrunc(r, x, ctx, &st); break;
    case DM_RINT:
        ctx->round = MPD_ROUND_HALF_EVEN;
        mpd_qround_to_int(r, x, ctx, &st);
        ctx->round = saved;
        break;
    default: return dm_generic_op(c, op, dst, a, b);
    }
    unsigned f = flags(st);
    if ((f & DM_F_INVALID) && mpd_isnan(r) && !mpd_isnan(x) &&
        (op == DM_SQRT || op == DM_LN || op == DM_LOG10 || op == DM_POW))
        f |= DM_F_DOMAIN;
    return f;
}

static unsigned mp_quantize(dm_ctx *c, int dst, int a, int places, dm_round r)
{
    S *s = ST(c);
    uint32_t st = 0;
    mpd_t *q = s->k;
    char t[32];
    snprintf(t, sizeof t, "1E%d", -places);
    uint32_t qst = 0; /* the quantum's own conditions are not the result's */
    mpd_qset_string(q, t, &s->ctx, &qst);
    int saved = s->ctx.round;
    s->ctx.round = rmap[r];
    mpd_qquantize(s->n[dst], s->n[a], q, &s->ctx, &st);
    s->ctx.round = saved;
    return flags(st);
}

static int mp_compare(dm_ctx *c, int a, int b)
{
    uint32_t st = 0;
    int r = mpd_qcmp(ST(c)->n[a], ST(c)->n[b], &st);
    return r == INT_MAX ? 2 : r;
}

static dm_kind mp_kind(dm_op op)
{
    switch (op) {
    case DM_CBRT: case DM_EXPM1: case DM_LOG1P:
    case DM_SIN: case DM_COS: case DM_TAN: case DM_ASIN: case DM_ACOS: case DM_ATAN: case DM_ATAN2:
    case DM_SIND: case DM_COSD: case DM_TAND: case DM_ASIND: case DM_ACOSD: case DM_ATAND:
    case DM_SINH: case DM_COSH: case DM_TANH:
        return DM_WRAPPER;
    default: return DM_NATIVE;
    }
}

static size_t mp_size(dm_ctx *c, int slot)
{
    mpd_t *n = ST(c)->n[slot];
    return sizeof *n + (size_t)n->alloc * sizeof(mpd_uint_t);
}

static long mp_adjexp(dm_ctx *c, int slot)
{
    mpd_t *n = ST(c)->n[slot];
    if (mpd_isspecial(n) || mpd_iszero(n)) return 0;
    return (long)mpd_adjexp(n);
}

static int mp_sign(dm_ctx *c, int slot)
{
    mpd_t *n = ST(c)->n[slot];
    if (mpd_isnan(n)) return 2;
    if (mpd_iszero(n)) return 0;
    return mpd_isnegative(n) ? -1 : 1;
}

static int mp_special(dm_ctx *c, int slot) { return mpd_isspecial(ST(c)->n[slot]); }

const dm_backend dm_backend_mpdec = {
    .name = "mpdec",
    .version = "libmpdec 4.0.1",
    .licence = "BSD-2-Clause",
    .fixed_prec = NULL,
    .max_prec = 1040,
    .open = mp_open,
    .close = mp_close,
    .set_range = mp_range,
    .parse = mp_parse,
    .format = mp_format,
    .op = mp_op,
    .quantize = mp_quantize,
    .compare = mp_compare,
    .kind = mp_kind,
    .num_size = mp_size,
    .set_work_prec = set_work_prec,
    .adjexp = mp_adjexp,
    .sign = mp_sign,
    .is_special = mp_special,
};
