/* The RPN calculator: a four-level stack (X, Y, Z, T), Last X and ten
 * storage registers, on the decimal numbers of dec.h. It follows the
 * HP 200LX's Calculator in RPN mode, which keeps the stack-lift rules of
 * HP's RPN calculators:
 *
 *  - Typing a number after an operation pushes the stack (X to Y, Y to Z,
 *    Z to T, T lost) first. After Enter or Clear X it does not: the number
 *    replaces X, so that Enter copies X for the next operation.
 *  - Enter pushes X (X stays, as a copy in Y) and disables that push.
 *  - A two-number operation takes Y and X, leaves the result in X, drops
 *    Z to Y and T to Z, and keeps T. Last X is the X it took.
 *  - Percent leaves Y as it was: X becomes X% of Y.
 *  - Recall and Last X push like a typed number.
 *  - An operation with no result (division by zero, the root of a
 *    negative number) changes nothing but ends the number being typed.
 *  - A result beyond 9.99999999999e99 is that number (of its sign), and
 *    one too small to show is zero.
 *
 * Like the apps, it needs no hardware layer. */
#ifndef E200_CALC_H
#define E200_CALC_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/dec.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_CALC_REGS 10
/* The longest number being typed: a sign, 12 digits, a point, an exponent
 * of a sign and two digits (as on the 200LX), and the NUL; with room to
 * spare. */
#define E200_CALC_ENTRY_MAX 24

typedef enum {
    E200_CALC_ENTER,
    E200_CALC_ADD,         /* Y + X */
    E200_CALC_SUB,         /* Y - X */
    E200_CALC_MUL,         /* Y × X */
    E200_CALC_DIV,         /* Y ÷ X */
    E200_CALC_PERCENT,     /* X% of Y, Y kept */
    E200_CALC_SQRT,
    E200_CALC_INVERSE,     /* 1/X */
    E200_CALC_CHS,         /* the sign of X, or of the exponent being typed */
    E200_CALC_SWAP,        /* X and Y */
    E200_CALC_ROLL_DOWN,   /* Y to X, Z to Y, T to Z, X to T */
    E200_CALC_LAST_X,
    E200_CALC_CLEAR_X,
    E200_CALC_CLEAR_STACK, /* X, Y, Z, T and Last X to zero */
    E200_CALC_CLEAR_REGS,  /* the registers to zero */
    /* Math functions (dec.h, "Functions"). Each but POW, PI, RAND and SEED
     * works on X alone, as SQRT does: Last X is the old X. */
    E200_CALC_POW,         /* Y^X, as ADD takes its two numbers */
    E200_CALC_SQUARE,
    E200_CALC_LN,
    E200_CALC_EXP,         /* e^X */
    E200_CALC_LOG,
    E200_CALC_ALOG,        /* 10^X */
    E200_CALC_SIN,         /* in the angle mode */
    E200_CALC_COS,
    E200_CALC_TAN,
    E200_CALC_ASIN,
    E200_CALC_ACOS,
    E200_CALC_ATAN,
    E200_CALC_TO_DEG,      /* radians to degrees */
    E200_CALC_TO_RAD,
    E200_CALC_TO_HR,       /* H.MMSS to hours */
    E200_CALC_TO_HMS,
    E200_CALC_ABS,
    E200_CALC_IP,          /* the whole part, toward zero */
    E200_CALC_FP,          /* the part after the point */
    E200_CALC_RND,         /* X rounded as it is shown (the style and places) */
    E200_CALC_FACT,        /* X! */
    E200_CALC_PI,          /* π into X, as RCL brings a number */
    E200_CALC_RAND,        /* a random number in [0, 1) into X, the same way */
    E200_CALC_SEED         /* X starts RAND's numbers anew; the stack stays */
} e200_calc_op;

typedef struct {
    e200_dec x, y, z, t, last_x;
    e200_dec reg[E200_CALC_REGS];
    bool lift;     /* typing or recalling a number pushes the stack first */
    bool entering; /* a number is being typed into X */
    char entry[E200_CALC_ENTRY_MAX]; /* as typed, while entering */
    /* How numbers are shown (dec.h); kept with the rest. */
    e200_dec_style style;
    int places;
    e200_dec_angle angle; /* the Angle Mode: degrees to start, as the 200LX */
    uint64_t rand_state;  /* RAND's state, kept too */
} e200_calc;

/* All zeros, shown with two places, as the 200LX starts. */
void e200_calc_init(e200_calc *c);

/* Type into X: a digit, '.' or 'e' (the exponent; "1e" when no digit came
 * before it). Returns false for a character that does not fit there (a
 * second point, a 13th digit, a 3rd exponent digit), which is ignored. */
bool e200_calc_type(e200_calc *c, char ch);

/* Take back the last character typed. With nothing typed, or once the
 * last character is gone, it clears X as E200_CALC_CLEAR_X. */
void e200_calc_backspace(e200_calc *c);

/* Apply `op`. Returns what dec.h says of the result; on DIV_ZERO and
 * INVALID nothing but the typing changed. */
e200_dec_status e200_calc_do(e200_calc *c, e200_calc_op op);

/* STO: put X in register `reg` (0-9), or with `op` '+', '-', '*' or '/'
 * do that to the register with X (register 3 ÷ X for '/'). */
e200_dec_status e200_calc_store(e200_calc *c, int reg, char op);

/* RCL: register `reg` to X, pushing as a typed number does. */
e200_dec_status e200_calc_recall(e200_calc *c, int reg);

/* Keep the stack, Last X, the registers, the display style, the angle mode
 * and RAND's state in `path`
 * (through safefile.h), and read them back. A number being typed is kept
 * as X. A missing or unreadable file leaves `c` as it was and returns
 * false; a line not understood is skipped. */
bool e200_calc_save(const e200_calc *c, const char *path);
bool e200_calc_load(e200_calc *c, const char *path);

#ifdef __cplusplus
}
#endif

#endif
