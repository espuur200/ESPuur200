/* MAPM 4.9.5a (Michael C. Ring), arbitrary precision.
 *
 * MAPM has no context, no rounding modes and no status flags: add, subtract
 * and multiply are exact, every other function takes the number of digits
 * wanted. To give a precision p, every result is rounded with m_apm_round
 * (half away from zero, the only mode) to p digits. Functions are computed
 * with GUARD extra digits first. Domain errors print a message on stderr
 * and give 0; this backend checks domains before calling, to report them.
 *
 * Native: arithmetic, sqrt, cbrt, exp, ln, log10, pow, sin, cos, tan and
 * the inverses, atan2, the hyperbolic functions, floor, ceil. Wrapper
 * (generic.c): expm1, log1p, the degree functions; REM and RINT are built
 * here from exact MAPM operations. Not thread-safe (global constants and
 * caches; MULTI_THREAD in the distribution wraps it with a lock). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dm.h"
#include "m_apm.h"

#define GUARD 6

typedef struct {
    M_APM n[DM_SLOTS];
    M_APM t1, t2, t3;
    int bad[DM_SLOTS];
    int work; /* digits for the next results */
} S;

#define ST(c) ((S *)(c)->state)

static int m_open(dm_ctx *c)
{
    if (c->round != DM_R_HALF_UP) return -1;
    S *s = calloc(1, sizeof *s);
    if (!s) return -1;
    for (int i = 0; i < DM_SLOTS; i++) s->n[i] = m_apm_init();
    s->t1 = m_apm_init();
    s->t2 = m_apm_init();
    s->t3 = m_apm_init();
    s->work = c->prec;
    c->state = s;
    return 0;
}

static void m_close(dm_ctx *c)
{
    S *s = ST(c);
    for (int i = 0; i < DM_SLOTS; i++) m_apm_free(s->n[i]);
    m_apm_free(s->t1);
    m_apm_free(s->t2);
    m_apm_free(s->t3);
    free(s);
    c->state = NULL;
}

/* Round r in place to the working precision; inexact if digits were lost. */
static unsigned fit(S *s, M_APM r)
{
    if (m_apm_sign(r) == 0) return 0;
    if (m_apm_significant_digits(r) <= s->work) return 0;
    m_apm_copy(s->t3, r);
    m_apm_round(r, s->work - 1, s->t3);
    return DM_F_INEXACT | DM_F_ROUNDED;
}

static unsigned m_parse(dm_ctx *c, int slot, const char *t)
{
    S *s = ST(c);
    /* Check the syntax ourselves: MAPM prints an error and gives 0 otherwise. */
    const char *p = t;
    if (*p == '+' || *p == '-') p++;
    int digits = 0;
    while (*p >= '0' && *p <= '9') p++, digits++;
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') p++, digits++;
    }
    if (digits && (*p == 'e' || *p == 'E')) {
        p++;
        if (*p == '+' || *p == '-') p++;
        int ed = 0;
        while (*p >= '0' && *p <= '9') p++, ed++;
        if (!ed) digits = 0;
    }
    if (!digits || *p) {
        s->bad[slot] = 1;
        return DM_F_INVALID | DM_F_NORESULT;
    }
    char buf[DM_TEXT_MAX];
    snprintf(buf, sizeof buf, "%s", t);
    m_apm_set_string(s->n[slot], buf);
    s->bad[slot] = 0;
    return fit(s, s->n[slot]); /* to the working precision, as the other backends parse */
}

static void m_format(dm_ctx *c, int slot, char *out, size_t cap)
{
    S *s = ST(c);
    if (s->bad[slot]) {
        snprintf(out, cap, "Error");
        return;
    }
    char buf[DM_TEXT_MAX + 32];
    if (m_apm_significant_digits(s->n[slot]) > DM_TEXT_MAX - 8) {
        snprintf(out, cap, "?");
        return;
    }
    m_apm_to_string(buf, -1, s->n[slot]);
    dm_plain_to_sci(buf, out, cap);
}

static void set_work_prec(dm_ctx *c, int p) { ST(c)->work = p; }

static unsigned dom(S *s, int dst)
{
    s->bad[dst] = 1;
    return DM_F_INVALID | DM_F_DOMAIN | DM_F_NORESULT;
}

static unsigned m_op(dm_ctx *c, dm_op op, int dst, int a, int b)
{
    S *s = ST(c);
    if (s->bad[a] || (dm_op_arity(op) == 2 && s->bad[b])) {
        s->bad[dst] = 1;
        return DM_F_INVALID | DM_F_NORESULT;
    }
    M_APM x = s->n[a], y = s->n[b], r = s->t1;
    int pl = s->work - 1 + GUARD; /* places after the first digit */
    int sx = m_apm_sign(x), sy = m_apm_sign(y);
    unsigned f = 0;
    switch (op) {
    case DM_ADD: m_apm_add(r, x, y); break;
    case DM_SUB: m_apm_subtract(r, x, y); break;
    case DM_MUL: m_apm_multiply(r, x, y); break;
    case DM_DIV:
        if (sy == 0) {
            s->bad[dst] = 1;
            return DM_F_DIVZERO | DM_F_NORESULT;
        }
        m_apm_divide(r, pl, x, y);
        break;
    case DM_INV:
        if (sx == 0) {
            s->bad[dst] = 1;
            return DM_F_DIVZERO | DM_F_NORESULT;
        }
        m_apm_reciprocal(r, pl, x);
        break;
    case DM_POW:
        if (sx < 0 && !m_apm_is_integer(y)) return dom(s, dst);
        if (sx == 0 && sy <= 0) return dom(s, dst);
        if (m_apm_is_integer(y) && m_apm_exponent(y) < 6) {
            char t[32];
            m_apm_to_integer_string(t, y);
            m_apm_integer_pow(r, pl, x, atoi(t));
        } else if (sx < 0) {
            /* negative base, whole exponent too large for integer_pow */
            m_apm_absolute_value(s->t2, x);
            m_apm_pow(r, pl, s->t2, y);
            if (m_apm_is_odd(y)) m_apm_negate(r, r);
        } else {
            m_apm_pow(r, pl, x, y);
        }
        break;
    case DM_ATAN2:
        if (sx == 0 && sy == 0) {
            m_apm_copy(r, MM_Zero);
            break;
        }
        m_apm_arctan2(r, pl, x, y);
        break;
    case DM_REM:
        /* x - trunc(x/y) y, the quotient taken with all its whole digits */
        if (sy == 0) return dom(s, dst);
        m_apm_divide(s->t2, m_apm_exponent(x) - m_apm_exponent(y) + 20 + pl, x, y);
        if (m_apm_sign(s->t2) < 0) m_apm_ceil(s->t3, s->t2);
        else m_apm_floor(s->t3, s->t2);
        m_apm_multiply(s->t2, s->t3, y);
        m_apm_subtract(r, x, s->t2);
        break;
    case DM_COPY: m_apm_copy(r, x); break;
    case DM_NEG: m_apm_negate(r, x); break;
    case DM_ABS: m_apm_absolute_value(r, x); break;
    case DM_SQ: m_apm_multiply(r, x, x); break;
    case DM_SQRT:
        if (sx < 0) return dom(s, dst);
        m_apm_sqrt(r, pl, x);
        break;
    case DM_CBRT: m_apm_cbrt(r, pl, x); break;
    case DM_EXP: m_apm_exp(r, pl, x); break;
    case DM_EXP10: m_apm_pow(r, pl, MM_Ten, x); break;
    case DM_LN:
    case DM_LOG10:
        if (sx <= 0) {
            s->bad[dst] = 1;
            return (sx == 0 ? DM_F_DIVZERO : DM_F_INVALID) | DM_F_DOMAIN | DM_F_NORESULT;
        }
        if (op == DM_LN) m_apm_log(r, pl, x);
        else m_apm_log10(r, pl, x);
        break;
    case DM_SIN: m_apm_sin(r, pl, x); break;
    case DM_COS: m_apm_cos(r, pl, x); break;
    case DM_TAN: m_apm_tan(r, pl, x); break;
    case DM_ASIN:
    case DM_ACOS:
        m_apm_absolute_value(s->t2, x);
        if (m_apm_compare(s->t2, MM_One) > 0) return dom(s, dst);
        if (op == DM_ASIN) m_apm_arcsin(r, pl, x);
        else m_apm_arccos(r, pl, x);
        break;
    case DM_ATAN: m_apm_arctan(r, pl, x); break;
    case DM_SINH: m_apm_sinh(r, pl, x); break;
    case DM_COSH: m_apm_cosh(r, pl, x); break;
    case DM_TANH: m_apm_tanh(r, pl, x); break;
    case DM_FLOOR: m_apm_floor(r, x); break;
    case DM_CEIL: m_apm_ceil(r, x); break;
    case DM_TRUNC:
        if (sx < 0) m_apm_ceil(r, x);
        else m_apm_floor(r, x);
        break;
    case DM_RINT:
        /* nearest, ties to even */
        m_apm_floor(s->t2, x);
        m_apm_subtract(s->t3, x, s->t2);
        {
            M_APM half = m_apm_init();
            m_apm_set_string(half, "0.5");
            int cmpv = m_apm_compare(s->t3, half);
            m_apm_free(half);
            if (cmpv > 0 || (cmpv == 0 && m_apm_is_odd(s->t2))) m_apm_add(r, s->t2, MM_One);
            else m_apm_copy(r, s->t2);
        }
        break;
    default: return dm_generic_op(c, op, dst, a, b);
    }
    f |= fit(s, r);
    m_apm_copy(s->n[dst], r);
    s->bad[dst] = 0;
    return f;
}

static unsigned m_quantize(dm_ctx *c, int dst, int a, int places, dm_round rm)
{
    S *s = ST(c);
    if (rm != DM_R_HALF_UP) return DM_F_UNSUPPORTED;
    if (s->bad[a]) return DM_F_INVALID | DM_F_NORESULT;
    M_APM x = s->n[a];
    if (m_apm_sign(x) == 0) {
        m_apm_copy(s->n[dst], x);
        return 0;
    }
    int sig = m_apm_exponent(x) + places; /* places after the first digit */
    if (sig < 0) {
        /* no digit left: one unit of the last place when |x| >= half of it */
        char t[32];
        M_APM half = m_apm_init(), unit = m_apm_init();
        snprintf(t, sizeof t, "5E%d", -places - 1);
        m_apm_set_string(half, t);
        snprintf(t, sizeof t, "1E%d", -places);
        m_apm_set_string(unit, t);
        m_apm_absolute_value(s->t2, x);
        if (sig == -1 && m_apm_compare(s->t2, half) >= 0) {
            if (m_apm_sign(x) < 0) m_apm_negate(s->n[dst], unit);
            else m_apm_copy(s->n[dst], unit);
        } else {
            m_apm_copy(s->n[dst], MM_Zero);
        }
        m_apm_free(half);
        m_apm_free(unit);
        return DM_F_INEXACT | DM_F_ROUNDED;
    }
    m_apm_copy(s->t2, x);
    m_apm_round(s->n[dst], sig, s->t2);
    return DM_F_INEXACT | DM_F_ROUNDED;
}

static int m_compare(dm_ctx *c, int a, int b)
{
    if (ST(c)->bad[a] || ST(c)->bad[b]) return 2;
    return m_apm_compare(ST(c)->n[a], ST(c)->n[b]);
}

static dm_kind m_kind(dm_op op)
{
    switch (op) {
    case DM_EXPM1: case DM_LOG1P:
    case DM_SIND: case DM_COSD: case DM_TAND: case DM_ASIND: case DM_ACOSD: case DM_ATAND:
        return DM_WRAPPER;
    default: return DM_NATIVE;
    }
}

static size_t m_size(dm_ctx *c, int slot)
{
    M_APM n = ST(c)->n[slot];
    return sizeof *n + (size_t)n->m_apm_malloclength;
}

static long m_adjexp(dm_ctx *c, int slot)
{
    M_APM n = ST(c)->n[slot];
    return m_apm_sign(n) == 0 ? 0 : m_apm_exponent(n);
}

static int m_sign(dm_ctx *c, int slot)
{
    if (ST(c)->bad[slot]) return 2;
    return m_apm_sign(ST(c)->n[slot]);
}

static int m_special(dm_ctx *c, int slot) { return ST(c)->bad[slot]; }

const dm_backend dm_backend_mapm = {
    .name = "mapm",
    .version = "MAPM 4.9.5a (LuaDist d3627e8)",
    .licence = "MAPM freeware licence",
    .fixed_prec = NULL,
    .max_prec = 400,
    .open = m_open,
    .close = m_close,
    .set_range = NULL,
    .parse = m_parse,
    .format = m_format,
    .op = m_op,
    .quantize = m_quantize,
    .compare = m_compare,
    .kind = m_kind,
    .num_size = m_size,
    .set_work_prec = set_work_prec,
    .adjexp = m_adjexp,
    .sign = m_sign,
    .is_special = m_special,
};
