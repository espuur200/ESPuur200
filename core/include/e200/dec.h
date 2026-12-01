/* Decimal numbers for the calculator: 12 significant digits, as HP's
 * financial calculators keep them, and an exponent from -99 to 99, the
 * HP 200LX Calculator's range.
 *
 * Every operation gives the exact result rounded to 12 digits, half away
 * from zero, so that 0.1 + 0.2 is 0.3 and results can be compared digit
 * for digit with an HP calculator. A result beyond the range is the
 * largest number of its sign (E200_DEC_OVERFLOW); one too small to show
 * is zero (E200_DEC_UNDERFLOW). An operation with no result (division by
 * zero, the root of a negative number) leaves `out` unchanged.
 *
 * A number is a value type: copy it freely. */
#ifndef E200_DEC_H
#define E200_DEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E200_DEC_DIGITS 12
#define E200_DEC_EXP_MAX 99

/* The value is coef × 10^(exp - 11): coef is 0 or has exactly 12 digits,
 * and exp is the power of ten of the first digit (as in 1.5e3). Zero has
 * coef 0, exp 0 and neg false. */
typedef struct {
    uint64_t coef;
    int16_t exp;
    bool neg;
} e200_dec;

/* From E200_DEC_DIV_ZERO on, the operation had no result and `out` is
 * unchanged (e200_dec_failed); each has the HP 200LX's message
 * (e200_dec_message). */
typedef enum {
    E200_DEC_OK = 0,
    E200_DEC_OVERFLOW,      /* the result is the largest number of its sign */
    E200_DEC_UNDERFLOW,     /* the result is zero */
    E200_DEC_DIV_ZERO,      /* no result */
    E200_DEC_INVALID,       /* no result: the root of a negative number */
    E200_DEC_LOG_ZERO,      /* the logarithm of 0 */
    E200_DEC_LOG_NEG,       /* the logarithm of a negative number */
    E200_DEC_POW_ZERO_ZERO, /* 0 to the power 0 */
    E200_DEC_POW_ZERO_NEG,  /* 0 to a negative power */
    E200_DEC_POW_NEG_FRAC,  /* a negative number to a power not whole */
    E200_DEC_FACT_BAD,      /* the factorial of a negative number or a fraction */
    E200_DEC_BAD_INPUT,     /* outside the function's domain (asin 2, tan 90°) */
    E200_DEC_NO_SOLUTION,   /* TVM: no value makes the others balance */
    E200_DEC_BAD_PYR,       /* TVM: P/YR not a whole number from 1 to 999 */
    E200_DEC_BAD_DATE,      /* not a date of the calendar, 1582-10-15 to 9999-12-31 */
    E200_DEC_NO_DATA        /* too few numbers in a list for the statistic */
} e200_dec_status;

/* Whether `s` means there was no result. */
bool e200_dec_failed(e200_dec_status s);

/* The 200LX's words for a status with no result ("Can't divide by 0"),
 * "Overflow" for E200_DEC_OVERFLOW, and NULL for the others. */
const char *e200_dec_message(e200_dec_status s);

/* How angles are measured, as the 200LX's Angle Mode. */
typedef enum {
    E200_DEC_DEG = 0,
    E200_DEC_RAD,
    E200_DEC_GRAD
} e200_dec_angle;

/* How a number is shown: a fixed number of decimal places, scientific or
 * engineering notation with `digits` places after the first digit, or as
 * many digits as it has. */
typedef enum {
    E200_DEC_FIX = 0,
    E200_DEC_SCI,
    E200_DEC_ENG,
    E200_DEC_ALL
} e200_dec_style;

/* The most places a style takes. */
#define E200_DEC_PLACES_MAX 11

/* Room for any formatted number, with commas and its terminating NUL. */
#define E200_DEC_TEXT_MAX 32

extern const e200_dec e200_dec_zero;

e200_dec e200_dec_from_int(int64_t v);
bool e200_dec_is_zero(e200_dec a);
e200_dec e200_dec_neg(e200_dec a);
e200_dec e200_dec_abs(e200_dec a);
/* -1, 0 or 1 as a is less than, equal to or greater than b. */
int e200_dec_cmp(e200_dec a, e200_dec b);

e200_dec_status e200_dec_add(e200_dec a, e200_dec b, e200_dec *out);
e200_dec_status e200_dec_sub(e200_dec a, e200_dec b, e200_dec *out);
e200_dec_status e200_dec_mul(e200_dec a, e200_dec b, e200_dec *out);
e200_dec_status e200_dec_div(e200_dec a, e200_dec b, e200_dec *out);
e200_dec_status e200_dec_sqrt(e200_dec a, e200_dec *out);

/* `a` rounded to `places` decimal places (0 or more), half away from
 * zero. */
e200_dec_status e200_dec_round_places(e200_dec a, int places, e200_dec *out);

/* `a` rounded to `sig` significant digits (1 to 12), half away from zero. */
e200_dec e200_dec_round_sig(e200_dec a, int sig);

/* The number c × 10^e, rounded once to 12 digits: the way every result is
 * made, open to the functions in decmath.c. `c` may have up to 20 digits. */
e200_dec_status e200_dec_make(bool neg, uint64_t c, long e, e200_dec *out);

/* ---- Functions (decmath.c) -------------------------------------------------
 *
 * Each works with 18 digits inside and rounds once to 12, so a result is
 * within one unit of the 12th digit of the true value, and exact where
 * that is a number of 12 digits (2^10, log 1000, sin 180° in degrees).
 * Angles are taken and given in `mode`. */

e200_dec_status e200_dec_pow(e200_dec y, e200_dec x, e200_dec *out); /* y^x */
e200_dec_status e200_dec_ln(e200_dec a, e200_dec *out);
e200_dec_status e200_dec_exp(e200_dec a, e200_dec *out);
e200_dec_status e200_dec_log(e200_dec a, e200_dec *out);  /* base 10 */
e200_dec_status e200_dec_alog(e200_dec a, e200_dec *out); /* 10^a */
e200_dec_status e200_dec_lnp1(e200_dec a, e200_dec *out); /* ln(1 + a) */
e200_dec_status e200_dec_expm1(e200_dec a, e200_dec *out); /* e^a - 1 */

e200_dec_status e200_dec_sin(e200_dec a, e200_dec_angle mode, e200_dec *out);
e200_dec_status e200_dec_cos(e200_dec a, e200_dec_angle mode, e200_dec *out);
e200_dec_status e200_dec_tan(e200_dec a, e200_dec_angle mode, e200_dec *out);
e200_dec_status e200_dec_asin(e200_dec a, e200_dec_angle mode, e200_dec *out);
e200_dec_status e200_dec_acos(e200_dec a, e200_dec_angle mode, e200_dec *out);
e200_dec_status e200_dec_atan(e200_dec a, e200_dec_angle mode, e200_dec *out);

/* π to 12 digits. */
e200_dec e200_dec_pi(void);
/* Degrees to radians and back. */
e200_dec_status e200_dec_to_rad(e200_dec a, e200_dec *out);
e200_dec_status e200_dec_to_deg(e200_dec a, e200_dec *out);
/* Hours (or degrees) and minutes and seconds as H.MMSS, to decimal hours
 * (to_hr) and back (to_hms). */
e200_dec_status e200_dec_to_hr(e200_dec a, e200_dec *out);
e200_dec_status e200_dec_to_hms(e200_dec a, e200_dec *out);

/* Rectangular (x, y) to polar (radius, angle in (-180°, 180°]) and back. */
e200_dec_status e200_dec_to_polar(e200_dec x, e200_dec y, e200_dec_angle mode, e200_dec *radius,
                                  e200_dec *angle);
e200_dec_status e200_dec_to_rect(e200_dec radius, e200_dec angle, e200_dec_angle mode,
                                 e200_dec *x, e200_dec *y);

/* The whole part (toward zero) and what is left. */
e200_dec e200_dec_ip(e200_dec a);
e200_dec e200_dec_fp(e200_dec a);

/* n! for a whole n from 0; combinations and permutations of n things
 * taken k at a time, whole numbers with 0 <= k <= n. */
e200_dec_status e200_dec_fact(e200_dec n, e200_dec *out);
e200_dec_status e200_dec_comb(e200_dec n, e200_dec k, e200_dec *out);
e200_dec_status e200_dec_perm(e200_dec n, e200_dec k, e200_dec *out);

/* ---- Money --------------------------------------------------------------
 *
 * Time value of money, as HP's financial calculators have it: with the
 * periodic rate i = I%YR / (100 × P/YR) and S = 1 in Begin mode, 0 in End,
 *
 *   0 = PV + (1 + i S) PMT (1 - (1 + i)^-N) / i + FV (1 + i)^-N
 *
 * (PV + PMT N + FV = 0 when i is 0). Money received is positive, paid out
 * negative. */
typedef enum {
    E200_TVM_N = 0,
    E200_TVM_I, /* I%YR, the nominal annual rate in percent */
    E200_TVM_PV,
    E200_TVM_PMT,
    E200_TVM_FV
} e200_tvm_var;

typedef struct {
    e200_dec v[5]; /* by e200_tvm_var */
    e200_dec pyr;  /* payments a year */
    bool begin;    /* payments at the start of each period */
} e200_tvm;

/* Work out `which` from the others and put it in t->v[which]. I%YR is
 * found by search (the root nearest the I%YR held); no root, or none for
 * N, PMT or FV, is E200_DEC_NO_SOLUTION. */
e200_dec_status e200_dec_tvm(e200_tvm *t, e200_tvm_var which);

/* Cash flows: the first flow at the start (its count is not used), then
 * groups of `count` equal flows (a whole number from 1), one a period.
 * NPV is their value now at periodic rate `rate_pct` (percent), NUS the
 * equal payment over all the periods with that value, NFV its value after
 * them. BAD_INPUT for a count not whole or below 1; NO_SOLUTION for a rate
 * at or below -100%. */
typedef struct {
    e200_dec amount;
    e200_dec count;
} e200_cflow;
typedef enum { E200_CFLOW_NPV, E200_CFLOW_NUS, E200_CFLOW_NFV } e200_cflow_value;
e200_dec_status e200_dec_cflow(const e200_cflow *f, int n, e200_dec rate_pct, e200_cflow_value which,
                               e200_dec *out);
/* The periodic rate (percent) at which NPV is 0: searched for from 1% as
 * TVM's I%YR is; NO_SOLUTION when there is none. */
e200_dec_status e200_dec_irr(const e200_cflow *f, int n, e200_dec *out);

/* v × (a / b) / (c / d), and a × b / c, rounded once (for units and
 * currencies). */
e200_dec_status e200_dec_ratio(e200_dec v, int64_t a, int64_t b, int64_t c, int64_t d, e200_dec *out);
e200_dec_status e200_dec_muldiv(e200_dec a, e200_dec b, e200_dec c, e200_dec *out);
/* (v + add) × a / b - sub, rounded once (for temperatures). */
e200_dec_status e200_dec_affine(e200_dec v, e200_dec add, int64_t a, int64_t b, e200_dec sub,
                                e200_dec *out);

/* Interest rates in percent, as HP Calc's Interest Rate Conversion has
 * them, for `pyr` periods a year. */
typedef enum {
    E200_RATE_NOM = 0, /* I%YR: nominal annual */
    E200_RATE_EFF,     /* EFF%: effective annual */
    E200_RATE_PER,     /* I%PER: periodic, I%YR / P/YR */
    E200_RATE_CONT,    /* CONT: compounded continuously */
    E200_RATE_360      /* 360/5: a 360-day rate compounded over 365 days */
} e200_rate;

e200_dec_status e200_dec_rate(e200_dec value, e200_rate from, e200_rate to, e200_dec pyr,
                              e200_dec *out);
/* The same, from a rate for `from_pyr` periods a year to one for `to_pyr`
 * at the same effective rate, in one step. */
e200_dec_status e200_dec_rate_pyr(e200_dec value, e200_rate from, e200_dec from_pyr, e200_rate to,
                                  e200_dec to_pyr, e200_dec *out);

/* ---- Dates ----------------------------------------------------------------
 *
 * A date is a number YYYY.MMDD (1996.0704), HP's year.month.day format,
 * from 1582.1015 to 9999.1231 in the Gregorian calendar; or, as HP Calc
 * follows the 200LX Setup's date format, DD.MMYYYY (4.071996) or MM.DDYYYY
 * (7.041996), once the order is set (datefmt.h sets it from Setup). */

typedef enum { E200_DATE_YMD = 0, E200_DATE_DMY, E200_DATE_MDY } e200_date_order;

/* The order dates are read and made in from now on (YMD at first). */
void e200_dec_set_date_order(e200_date_order order);
e200_date_order e200_dec_date_order(void);
/* A date written in order `from` as the order now set has it; zero when it
 * is no date in `from`. */
e200_dec e200_dec_date_reorder(e200_dec d, e200_date_order from);

/* Whether `d` is such a date; its parts if so. */
bool e200_dec_date_split(e200_dec d, int *year, int *month, int *day);
e200_dec e200_dec_date_make(int year, int month, int day);
/* `d` moved by `days` (a whole number, - for earlier). */
e200_dec_status e200_dec_date_add(e200_dec d, e200_dec days, e200_dec *out);
/* Days from d1 to d2: on the calendar (basis 0), 365-day years (1: no
 * February 29ths), or 360-day years of 30-day months (2). */
e200_dec_status e200_dec_date_diff(e200_dec d1, e200_dec d2, int basis, e200_dec *out);
/* 0 Sunday to 6 Saturday, or -1 for no date. */
int e200_dec_date_weekday(e200_dec d);

/* Read a number: an optional sign, digits with at most one '.', and an
 * optional exponent (e or E, an optional sign, digits), with nothing
 * before or after. Digits past the 12th are rounded. Returns
 * E200_DEC_INVALID for anything else, leaving `out` unchanged. */
e200_dec_status e200_dec_parse(const char *s, e200_dec *out);

/* Every digit, in a form e200_dec_parse reads back to the same number:
 * "0", "-1.5e3", "1.23456789012e-5". `cap` of E200_DEC_TEXT_MAX is always
 * enough. */
void e200_dec_to_string(e200_dec a, char *out, size_t cap);

/* As the calculator shows it, in `style` with `places`, and commas between
 * the thousands when `commas`. FIX follows the 200LX: at most 12 digits
 * (its 16 are its precision; 12 are ours), so fewer places when the whole
 * part is long, and SCI with `places` when the whole part alone has more
 * than 12 ("1.00e12"). A number that is not zero but would show as zero
 * gets the places that show its first digit ("0.001" in Fix 2), or SCI
 * when that needs more than 11. With no places the point stays ("5.").
 * Exponents are written as on the 200LX, "1.325e4". */
void e200_dec_format(e200_dec a, e200_dec_style style, int places, bool commas, char *out,
                     size_t cap);

#ifdef __cplusplus
}
#endif

#endif
