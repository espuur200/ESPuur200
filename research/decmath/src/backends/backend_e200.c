/* ESPuur200's own engine (core/src/dec.c and decmath.c), the incumbent:
 * 12 digits, exponent -99..99, half away from zero, functions computed in
 * 18 digits and rounded once. Compiled here straight from core/src.
 *
 * Only precision 12 and DM_R_HALF_UP exist. The engine has no Inexact flag,
 * no infinities, NaNs, signed zeros or subnormals: a failed operation gives
 * no result (DM_F_NORESULT, the slot then reads "Error"), overflow gives the
 * largest number and underflow zero, as on the HP 200LX. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dm.h"
#include "e200/dec.h"

typedef struct {
    e200_dec n[DM_SLOTS];
    unsigned char bad[DM_SLOTS];
} S;

#define ST(c) ((S *)(c)->state)

static int e_open(dm_ctx *c)
{
    if (c->round != DM_R_HALF_UP) return -1;
    S *s = calloc(1, sizeof *s);
    if (!s) return -1;
    c->state = s;
    return 0;
}

static void e_close(dm_ctx *c)
{
    free(c->state);
    c->state = NULL;
}

static unsigned status(e200_dec_status st)
{
    switch (st) {
    case E200_DEC_OK: return 0;
    case E200_DEC_OVERFLOW: return DM_F_OVERFLOW | DM_F_INEXACT;
    case E200_DEC_UNDERFLOW: return DM_F_UNDERFLOW | DM_F_INEXACT;
    case E200_DEC_DIV_ZERO: return DM_F_DIVZERO | DM_F_NORESULT;
    case E200_DEC_LOG_ZERO: return DM_F_DIVZERO | DM_F_DOMAIN | DM_F_NORESULT;
    default: return DM_F_INVALID | DM_F_DOMAIN | DM_F_NORESULT;
    }
}

static unsigned e_parse(dm_ctx *c, int slot, const char *t)
{
    e200_dec d;
    e200_dec_status st = e200_dec_parse(t, &d);
    if (e200_dec_failed(st)) {
        ST(c)->bad[slot] = 1;
        return DM_F_INVALID | DM_F_NORESULT;
    }
    ST(c)->n[slot] = d;
    ST(c)->bad[slot] = 0;
    return status(st);
}

static void e_format(dm_ctx *c, int slot, char *out, size_t cap)
{
    if (ST(c)->bad[slot]) {
        snprintf(out, cap, "Error");
        return;
    }
    char t[E200_DEC_TEXT_MAX];
    e200_dec_to_string(ST(c)->n[slot], t, sizeof t);
    dm_plain_to_sci(t, out, cap);
}

typedef e200_dec_status (*fn1)(e200_dec, e200_dec *);
typedef e200_dec_status (*fna)(e200_dec, e200_dec_angle, e200_dec *);

static unsigned e_op(dm_ctx *c, dm_op op, int dst, int a, int b)
{
    S *s = ST(c);
    if (s->bad[a] || (dm_op_arity(op) == 2 && s->bad[b])) {
        s->bad[dst] = 1;
        return DM_F_INVALID | DM_F_NORESULT;
    }
    e200_dec x = s->n[a], y = s->n[b], r = s->n[dst], ang;
    e200_dec_status st = E200_DEC_OK;
    fn1 f1 = NULL;
    fna fa = NULL;
    e200_dec_angle mode = E200_DEC_RAD;
    switch (op) {
    case DM_ADD: st = e200_dec_add(x, y, &r); break;
    case DM_SUB: st = e200_dec_sub(x, y, &r); break;
    case DM_MUL: st = e200_dec_mul(x, y, &r); break;
    case DM_DIV: st = e200_dec_div(x, y, &r); break;
    case DM_POW: st = e200_dec_pow(x, y, &r); break;
    case DM_ATAN2: st = e200_dec_to_polar(y, x, E200_DEC_RAD, &ang, &r); break;
    case DM_COPY: r = x; break;
    case DM_NEG: r = e200_dec_neg(x); break;
    case DM_ABS: r = e200_dec_abs(x); break;
    case DM_INV: st = e200_dec_div(e200_dec_from_int(1), x, &r); break;
    case DM_SQ: st = e200_dec_mul(x, x, &r); break;
    case DM_SQRT: f1 = e200_dec_sqrt; break;
    case DM_EXP: f1 = e200_dec_exp; break;
    case DM_EXPM1: f1 = e200_dec_expm1; break;
    case DM_EXP10: f1 = e200_dec_alog; break;
    case DM_LN: f1 = e200_dec_ln; break;
    case DM_LOG10: f1 = e200_dec_log; break;
    case DM_LOG1P: f1 = e200_dec_lnp1; break;
    case DM_SIND: mode = E200_DEC_DEG; /* fall through */
    case DM_SIN: fa = e200_dec_sin; break;
    case DM_COSD: mode = E200_DEC_DEG; /* fall through */
    case DM_COS: fa = e200_dec_cos; break;
    case DM_TAND: mode = E200_DEC_DEG; /* fall through */
    case DM_TAN: fa = e200_dec_tan; break;
    case DM_ASIND: mode = E200_DEC_DEG; /* fall through */
    case DM_ASIN: fa = e200_dec_asin; break;
    case DM_ACOSD: mode = E200_DEC_DEG; /* fall through */
    case DM_ACOS: fa = e200_dec_acos; break;
    case DM_ATAND: mode = E200_DEC_DEG; /* fall through */
    case DM_ATAN: fa = e200_dec_atan; break;
    case DM_TRUNC: r = e200_dec_ip(x); break;
    case DM_FLOOR:
    case DM_CEIL: {
        r = e200_dec_ip(x);
        e200_dec fp = e200_dec_fp(x);
        if (!e200_dec_is_zero(fp)) {
            if (op == DM_FLOOR && x.neg) st = e200_dec_sub(r, e200_dec_from_int(1), &r);
            if (op == DM_CEIL && !x.neg) st = e200_dec_add(r, e200_dec_from_int(1), &r);
        }
        break;
    }
    default: return DM_F_UNSUPPORTED;
    }
    if (f1) st = f1(x, &r);
    if (fa) st = fa(x, mode, &r);
    unsigned f = status(st);
    if (f & DM_F_NORESULT) {
        s->bad[dst] = 1;
    } else {
        s->n[dst] = r;
        s->bad[dst] = 0;
    }
    return f;
}

static unsigned e_quantize(dm_ctx *c, int dst, int a, int places, dm_round r)
{
    S *s = ST(c);
    if (r != DM_R_HALF_UP) return DM_F_UNSUPPORTED;
    if (s->bad[a]) return DM_F_INVALID | DM_F_NORESULT;
    e200_dec out;
    unsigned f = status(e200_dec_round_places(s->n[a], places, &out));
    if (!(f & DM_F_NORESULT)) s->n[dst] = out, s->bad[dst] = 0;
    return f;
}

static int e_compare(dm_ctx *c, int a, int b)
{
    if (ST(c)->bad[a] || ST(c)->bad[b]) return 2;
    return e200_dec_cmp(ST(c)->n[a], ST(c)->n[b]);
}

static dm_kind e_kind(dm_op op)
{
    switch (op) {
    case DM_REM: case DM_CBRT: case DM_SINH: case DM_COSH: case DM_TANH: case DM_RINT:
        return DM_UNSUPPORTED;
    case DM_FLOOR: case DM_CEIL:
        return DM_WRAPPER;
    default: return DM_NATIVE;
    }
}

static size_t e_size(dm_ctx *c, int slot)
{
    (void)c, (void)slot;
    return sizeof(e200_dec);
}

static int e_sign(dm_ctx *c, int slot)
{
    e200_dec x = ST(c)->n[slot];
    return e200_dec_is_zero(x) ? 0 : x.neg ? -1 : 1;
}
static int e_special(dm_ctx *c, int slot) { return ST(c)->bad[slot]; }
static long e_adjexp(dm_ctx *c, int slot) { return ST(c)->n[slot].exp; }

static const int fixed12[] = {12, 0};

const dm_backend dm_backend_e200 = {
    .name = "e200",
    .version = "ESPuur200 core dec.c/decmath.c (12 digits, +-99)",
    .licence = "project's own",
    .fixed_prec = fixed12,
    .max_prec = 12,
    .open = e_open,
    .close = e_close,
    .set_range = NULL,
    .parse = e_parse,
    .format = e_format,
    .op = e_op,
    .quantize = e_quantize,
    .compare = e_compare,
    .kind = e_kind,
    .num_size = e_size,
    .set_work_prec = NULL,
    .adjexp = e_adjexp,
    .sign = e_sign,
    .is_special = e_special,
};
