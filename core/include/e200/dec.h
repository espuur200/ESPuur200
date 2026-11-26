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

typedef enum {
    E200_DEC_OK = 0,
    E200_DEC_OVERFLOW,  /* the result is the largest number of its sign */
    E200_DEC_UNDERFLOW, /* the result is zero */
    E200_DEC_DIV_ZERO,  /* no result */
    E200_DEC_INVALID    /* no result: the root of a negative number */
} e200_dec_status;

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
