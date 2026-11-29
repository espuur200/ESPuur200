/* The binary baseline: C double (IEEE binary64) and <math.h>. Not decimal:
 * "0.1" is the nearest binary64 value, and a value is written with its
 * exact decimal expansion (%.767g: every double exactly), so the test driver sees what is held. Degrees go through
 * x * (π/180) with π as a double, as a typical C calculator would; quantize
 * is snprintf("%.*f") and strtod, C's usual display rounding (it rounds the
 * binary value, not the decimal one typed). Only half-even (the FPU's
 * round-to-nearest) and precision 16 are offered. Built without
 * -ffast-math. */
#include <fenv.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dm.h"

typedef struct {
    double n[DM_SLOTS];
} S;

#define ST(c) ((S *)(c)->state)

static int d_open(dm_ctx *c)
{
    if (c->round != DM_R_HALF_EVEN) return -1;
    c->state = calloc(1, sizeof(S));
    return c->state ? 0 : -1;
}

static void d_close(dm_ctx *c)
{
    free(c->state);
    c->state = NULL;
}

static void clear(void)
{
#ifdef FE_ALL_EXCEPT
    feclearexcept(FE_ALL_EXCEPT);
#endif
}

static unsigned flags(void)
{
    unsigned f = 0;
#ifdef FE_INEXACT
    if (fetestexcept(FE_INEXACT)) f |= DM_F_INEXACT | DM_F_ROUNDED;
#endif
#ifdef FE_OVERFLOW
    if (fetestexcept(FE_OVERFLOW)) f |= DM_F_OVERFLOW;
#endif
#ifdef FE_UNDERFLOW
    if (fetestexcept(FE_UNDERFLOW)) f |= DM_F_UNDERFLOW;
#endif
#ifdef FE_DIVBYZERO
    if (fetestexcept(FE_DIVBYZERO)) f |= DM_F_DIVZERO;
#endif
#ifdef FE_INVALID
    if (fetestexcept(FE_INVALID)) f |= DM_F_INVALID;
#endif
    return f;
}

static unsigned d_parse(dm_ctx *c, int slot, const char *t)
{
    char *end;
    clear();
    double v = strtod(t, &end);
    unsigned f = flags() & ~(unsigned)DM_F_UNDERFLOW;
    if (end == t || *end) {
        ST(c)->n[slot] = NAN;
        return DM_F_INVALID;
    }
    ST(c)->n[slot] = v;
    return f;
}

static void d_format(dm_ctx *c, int slot, char *out, size_t cap)
{
    char t[DM_TEXT_MAX];
    double v = ST(c)->n[slot];
    if (isnan(v)) {
        snprintf(out, cap, "NaN");
        return;
    }
    snprintf(t, sizeof t, "%.767g", v);
    dm_plain_to_sci(t, out, cap);
}

static const double DEG = 3.14159265358979323846 / 180.0;

static unsigned d_op(dm_ctx *c, dm_op op, int dst, int a, int b)
{
    double x = ST(c)->n[a], y = ST(c)->n[b], r;
    clear();
    switch (op) {
    case DM_ADD: r = x + y; break;
    case DM_SUB: r = x - y; break;
    case DM_MUL: r = x * y; break;
    case DM_DIV: r = x / y; break;
    case DM_POW: r = pow(x, y); break;
    case DM_ATAN2: r = atan2(x, y); break;
    case DM_REM: r = fmod(x, y); break;
    case DM_COPY: r = x; break;
    case DM_NEG: r = -x; break;
    case DM_ABS: r = fabs(x); break;
    case DM_INV: r = 1.0 / x; break;
    case DM_SQ: r = x * x; break;
    case DM_SQRT: r = sqrt(x); break;
    case DM_CBRT: r = cbrt(x); break;
    case DM_EXP: r = exp(x); break;
    case DM_EXPM1: r = expm1(x); break;
    case DM_EXP10: r = pow(10.0, x); break;
    case DM_LN: r = log(x); break;
    case DM_LOG10: r = log10(x); break;
    case DM_LOG1P: r = log1p(x); break;
    case DM_SIN: r = sin(x); break;
    case DM_COS: r = cos(x); break;
    case DM_TAN: r = tan(x); break;
    case DM_ASIN: r = asin(x); break;
    case DM_ACOS: r = acos(x); break;
    case DM_ATAN: r = atan(x); break;
    case DM_SIND: r = sin(x * DEG); break;
    case DM_COSD: r = cos(x * DEG); break;
    case DM_TAND: r = tan(x * DEG); break;
    case DM_ASIND: r = asin(x) / DEG; break;
    case DM_ACOSD: r = acos(x) / DEG; break;
    case DM_ATAND: r = atan(x) / DEG; break;
    case DM_SINH: r = sinh(x); break;
    case DM_COSH: r = cosh(x); break;
    case DM_TANH: r = tanh(x); break;
    case DM_FLOOR: r = floor(x); break;
    case DM_CEIL: r = ceil(x); break;
    case DM_TRUNC: r = trunc(x); break;
    case DM_RINT: r = nearbyint(x); break;
    default: return DM_F_UNSUPPORTED;
    }
    unsigned f = flags();
    ST(c)->n[dst] = r;
    if (isnan(r) && !isnan(x) && !isnan(y)) f |= DM_F_INVALID | (op >= DM_SQRT || op == DM_POW ? DM_F_DOMAIN : 0);
    return f;
}

static unsigned d_quantize(dm_ctx *c, int dst, int a, int places, dm_round r)
{
    if (r != DM_R_HALF_EVEN) return DM_F_UNSUPPORTED;
    char t[400];
    snprintf(t, sizeof t, "%.*f", places, ST(c)->n[a]);
    ST(c)->n[dst] = strtod(t, NULL);
    return DM_F_INEXACT;
}

static int d_compare(dm_ctx *c, int a, int b)
{
    double x = ST(c)->n[a], y = ST(c)->n[b];
    if (isnan(x) || isnan(y)) return 2;
    return x < y ? -1 : x > y ? 1 : 0;
}

static dm_kind d_kind(dm_op op)
{
    switch (op) {
    case DM_SIND: case DM_COSD: case DM_TAND: case DM_ASIND: case DM_ACOSD: case DM_ATAND:
    case DM_EXP10:
        return DM_WRAPPER;
    default: return DM_NATIVE;
    }
}

static size_t d_size(dm_ctx *c, int slot)
{
    (void)c, (void)slot;
    return sizeof(double);
}

static const int fixed16[] = {16, 0};

const dm_backend dm_backend_double = {
    .name = "double",
    .version = "C double + libm",
    .licence = "-",
    .fixed_prec = fixed16,
    .max_prec = 16,
    .open = d_open,
    .close = d_close,
    .set_range = NULL,
    .parse = d_parse,
    .format = d_format,
    .op = d_op,
    .quantize = d_quantize,
    .compare = d_compare,
    .kind = d_kind,
    .num_size = d_size,
};
