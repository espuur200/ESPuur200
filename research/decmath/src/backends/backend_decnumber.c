/* IBM decNumber (ICU 3.68), the general arbitrary-precision decNumber type.
 *
 * Native: arithmetic, power, square root, exp, ln, log10, remainder,
 * to-integral, quantize, compare. Wrapper (generic.c): cbrt, expm1, log1p,
 * the trigonometric and hyperbolic functions, the degree functions.
 *
 * Every slot holds a decNumber big enough for DM_DECNUM_DIGITS digits
 * (generic.c needs up to precision + 10 + the argument's exponent for the
 * reduction of large radians). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dm.h"

#ifndef DM_DECNUM_DIGITS
#define DM_DECNUM_DIGITS 1050
#endif
#define DECNUMDIGITS DM_DECNUM_DIGITS
#include "decNumber.h"

typedef struct {
    decContext set;
    decNumber n[DM_SLOTS];
    char text[DM_DECNUM_DIGITS + 32];
} S;

#define ST(c) ((S *)(c)->state)

static const enum rounding rmap[DM_R_COUNT] = {
    DEC_ROUND_HALF_EVEN, DEC_ROUND_HALF_UP, DEC_ROUND_HALF_DOWN, DEC_ROUND_DOWN,
    DEC_ROUND_CEILING,   DEC_ROUND_FLOOR,   DEC_ROUND_UP,
};

static unsigned flags(uint32_t st)
{
    unsigned f = 0;
    if (st & DEC_Inexact) f |= DM_F_INEXACT;
    if (st & DEC_Rounded) f |= DM_F_ROUNDED;
    if (st & DEC_Overflow) f |= DM_F_OVERFLOW;
    if (st & DEC_Underflow) f |= DM_F_UNDERFLOW;
    if (st & DEC_Subnormal) f |= DM_F_SUBNORMAL;
    if (st & DEC_Division_by_zero) f |= DM_F_DIVZERO;
    if (st & (DEC_Invalid_operation | DEC_Division_impossible | DEC_Division_undefined |
              DEC_Conversion_syntax | DEC_Invalid_context | DEC_Insufficient_storage))
        f |= DM_F_INVALID;
    if (st & DEC_Clamped) f |= DM_F_CLAMPED;
    return f;
}

static int dn_open(dm_ctx *c)
{
    S *s = calloc(1, sizeof *s);
    if (!s) return -1;
    decContextDefault(&s->set, DEC_INIT_BASE);
    s->set.traps = 0;
    s->set.digits = c->prec;
    s->set.round = rmap[c->round];
    long emax, emin;
    int clamp;
    dm_default_range(c->prec, &emax, &emin, &clamp);
    s->set.emax = (int32_t)emax;
    s->set.emin = (int32_t)emin;
    s->set.clamp = (uint8_t)clamp;
    for (int i = 0; i < DM_SLOTS; i++) decNumberZero(&s->n[i]);
    c->state = s;
    return 0;
}

static void dn_close(dm_ctx *c)
{
    free(c->state);
    c->state = NULL;
}

static int dn_range(dm_ctx *c, long emax, long emin, int clamp)
{
    ST(c)->set.emax = (int32_t)emax;
    ST(c)->set.emin = (int32_t)emin;
    ST(c)->set.clamp = (uint8_t)clamp;
    return 0;
}

static unsigned dn_parse(dm_ctx *c, int slot, const char *t)
{
    S *s = ST(c);
    s->set.status = 0;
    decNumberFromString(&s->n[slot], t, &s->set);
    return flags(s->set.status);
}

static void dn_format(dm_ctx *c, int slot, char *out, size_t cap)
{
    S *s = ST(c);
    decNumberToString(&s->n[slot], s->text);
    snprintf(out, cap, "%s", s->text);
}

static void set_work_prec(dm_ctx *c, int p) { ST(c)->set.digits = p; }

static unsigned dn_op(dm_ctx *c, dm_op op, int dst, int a, int b)
{
    S *s = ST(c);
    decNumber *r = &s->n[dst], *x = &s->n[a], *y = &s->n[b];
    decNumber one;
    enum rounding saved = s->set.round;
    s->set.status = 0;
    switch (op) {
    case DM_ADD: decNumberAdd(r, x, y, &s->set); break;
    case DM_SUB: decNumberSubtract(r, x, y, &s->set); break;
    case DM_MUL: decNumberMultiply(r, x, y, &s->set); break;
    case DM_DIV: decNumberDivide(r, x, y, &s->set); break;
    case DM_POW: decNumberPower(r, x, y, &s->set); break;
    case DM_REM: decNumberRemainder(r, x, y, &s->set); break;
    case DM_COPY:
        if (decNumberIsZero(x)) decNumberCopy(r, x);
        else decNumberPlus(r, x, &s->set);
        break;
    case DM_NEG: decNumberCopyNegate(r, x); break;
    case DM_ABS: decNumberCopyAbs(r, x); break;
    case DM_INV:
        decNumberFromString(&one, "1", &s->set);
        decNumberDivide(r, &one, x, &s->set);
        break;
    case DM_SQ: decNumberMultiply(r, x, x, &s->set); break;
    case DM_SQRT: decNumberSquareRoot(r, x, &s->set); break;
    case DM_EXP: decNumberExp(r, x, &s->set); break;
    case DM_EXP10:
        decNumberFromString(&one, "10", &s->set);
        decNumberPower(r, &one, x, &s->set);
        break;
    case DM_LN: decNumberLn(r, x, &s->set); break;
    case DM_LOG10: decNumberLog10(r, x, &s->set); break;
    case DM_FLOOR:
    case DM_CEIL:
    case DM_TRUNC:
    case DM_RINT:
        s->set.round = op == DM_FLOOR ? DEC_ROUND_FLOOR
                       : op == DM_CEIL ? DEC_ROUND_CEILING
                       : op == DM_TRUNC ? DEC_ROUND_DOWN
                                        : DEC_ROUND_HALF_EVEN;
        decNumberToIntegralValue(r, x, &s->set);
        s->set.round = saved;
        break;
    default: return dm_generic_op(c, op, dst, a, b);
    }
    unsigned f = flags(s->set.status);
    if ((f & DM_F_INVALID) && decNumberIsNaN(r) && !decNumberIsNaN(x) &&
        (op == DM_SQRT || op == DM_LN || op == DM_LOG10 || op == DM_POW))
        f |= DM_F_DOMAIN;
    return f;
}

static unsigned dn_quantize(dm_ctx *c, int dst, int a, int places, dm_round r)
{
    S *s = ST(c);
    char t[32];
    decNumber q;
    snprintf(t, sizeof t, "1E%d", -places);
    enum rounding saved = s->set.round;
    decNumberFromString(&q, t, &s->set);
    s->set.status = 0; /* the quantum's own conditions (Subnormal) are not the result's */
    s->set.round = rmap[r];
    decNumberQuantize(&s->n[dst], &s->n[a], &q, &s->set);
    s->set.round = saved;
    return flags(s->set.status);
}

static int dn_compare(dm_ctx *c, int a, int b)
{
    S *s = ST(c);
    decNumber r;
    s->set.status = 0;
    decNumberCompare(&r, &s->n[a], &s->n[b], &s->set);
    if (decNumberIsNaN(&r)) return 2;
    if (decNumberIsZero(&r)) return 0;
    return decNumberIsNegative(&r) ? -1 : 1;
}

static dm_kind dn_kind(dm_op op)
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

static size_t dn_size(dm_ctx *c, int slot)
{
    (void)slot;
    /* What a decNumber sized for the context's precision needs. */
    return offsetof(decNumber, lsu) + (size_t)((c->prec + DECDPUN - 1) / DECDPUN) * sizeof(decNumberUnit);
}

static long dn_adjexp(dm_ctx *c, int slot)
{
    decNumber *n = &ST(c)->n[slot];
    if (decNumberIsZero(n) || decNumberIsSpecial(n)) return 0;
    return n->exponent + n->digits - 1;
}

static int dn_sign(dm_ctx *c, int slot)
{
    decNumber *n = &ST(c)->n[slot];
    if (decNumberIsNaN(n)) return 2;
    if (decNumberIsZero(n)) return 0;
    return decNumberIsNegative(n) ? -1 : 1;
}

static int dn_special(dm_ctx *c, int slot) { return decNumberIsSpecial(&ST(c)->n[slot]) != 0; }

const dm_backend dm_backend_decnumber = {
    .name = "decnumber",
    .version = "decNumber ICU 3.68",
    .licence = "ICU License",
    .fixed_prec = NULL,
    .max_prec = DM_DECNUM_DIGITS,
    .open = dn_open,
    .close = dn_close,
    .set_range = dn_range,
    .parse = dn_parse,
    .format = dn_format,
    .op = dn_op,
    .quantize = dn_quantize,
    .compare = dn_compare,
    .kind = dn_kind,
    .num_size = dn_size,
    .set_work_prec = set_work_prec,
    .adjexp = dn_adjexp,
    .sign = dn_sign,
    .is_special = dn_special,
};
