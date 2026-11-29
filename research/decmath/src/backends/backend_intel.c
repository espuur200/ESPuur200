/* Intel Decimal Floating-Point Math Library 2.0 Update 2, BID encoding:
 * decimal64 (16 digits, "intel64") and decimal128 (34 digits, "intel128").
 *
 * Native: everything but the degree functions, which the wrapper builds by
 * reducing the angle exactly in decimal (fmod by 360 and 90) and calling the
 * native function at the format's own precision. The transcendental
 * functions convert to binary (double, 80-bit or Intel's own 128-bit
 * "dpml" quad code in LIBRARY/float128) and back; see the report. Built
 * with DECIMAL_CALL_BY_REFERENCE 0, DECIMAL_GLOBAL_ROUNDING 0 and
 * DECIMAL_GLOBAL_EXCEPTION_FLAGS 0, so rounding and flags travel with each
 * call and the library keeps no global state for them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dm.h"

#include "bid_conf.h"
#include "bid_functions.h"

/* BID has no half-down and no round-away-from-zero. */
static const int rmap[DM_R_COUNT] = {
    BID_ROUNDING_TO_NEAREST, BID_ROUNDING_TIES_AWAY, -1, BID_ROUNDING_TO_ZERO,
    BID_ROUNDING_UP,         BID_ROUNDING_DOWN,      -1,
};

static unsigned iflags(_IDEC_flags fl)
{
    unsigned f = 0;
    if (fl & BID_INEXACT_EXCEPTION) f |= DM_F_INEXACT | DM_F_ROUNDED;
    if (fl & BID_UNDERFLOW_EXCEPTION) f |= DM_F_UNDERFLOW;
    if (fl & BID_OVERFLOW_EXCEPTION) f |= DM_F_OVERFLOW;
    if (fl & BID_ZERO_DIVIDE_EXCEPTION) f |= DM_F_DIVZERO;
    if (fl & BID_INVALID_EXCEPTION) f |= DM_F_INVALID;
    return f;
}

/* "+1234E-3", "-Inf", "+NaN", "+SNaN" to to-sci-string form. */
static void intel_to_sci(const char *s, char *out, size_t cap)
{
    int neg = s[0] == '-';
    if (s[0] == '+' || s[0] == '-') s++;
    if (strncmp(s, "Inf", 3) == 0) {
        snprintf(out, cap, "%sInfinity", neg ? "-" : "");
        return;
    }
    if (strncmp(s, "NaN", 3) == 0 || strncmp(s, "SNaN", 4) == 0) {
        snprintf(out, cap, "%s%s", neg ? "-" : "", s[0] == 'S' ? "sNaN" : "NaN");
        return;
    }
    char digits[DM_TEXT_MAX];
    size_t k = 0;
    while (*s >= '0' && *s <= '9' && k + 1 < sizeof digits) digits[k++] = *s++;
    digits[k] = 0;
    long e = 0;
    if (*s == 'E' || *s == 'e') e = strtol(s + 1, NULL, 10);
    dm_sci_string(neg, digits, e, out, cap);
}

static unsigned intel64_via128(dm_ctx *c, dm_op op, int dst, int a);
extern const dm_backend dm_backend_intel_128;

#define W 64
#define T BID_UINT64
#define P 16
#define NAME "64"
#include "intel_impl.h"
#undef W
#undef T
#undef P
#undef NAME

#define W 128
#define T BID_UINT128
#define P 34
#define NAME "128"
#include "intel_impl.h"

/* intel64's degree functions: the argument widened to decimal128 (exact),
 * the wrapper's exact reduction and the native function at 34 digits, then
 * one rounding to decimal64. */
static unsigned intel64_via128(dm_ctx *c, dm_op op, int dst, int a)
{
    dm_ctx w;
    if (dm_open(&w, &dm_backend_intel_128, 34, c->round) != 0) return DM_F_UNSUPPORTED;
    _IDEC_flags fl = 0;
    ((S_128 *)w.state)->n[0] = bid64_to_bid128(((S_64 *)c->state)->n[a], &fl);
    unsigned f = dm_generic_op(&w, op, 1, 0, 0);
    fl = 0;
    ((S_64 *)c->state)->n[dst] =
        bid128_to_bid64(((S_128 *)w.state)->n[1], (_IDEC_round)rmap[c->round], &fl);
    dm_close(&w);
    return f | iflags(fl);
}
