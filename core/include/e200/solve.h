/* The Solver's equations and how they are solved, after the HP 200LX's
 * Solver (User's Guide, chapter 19). Its basic language:
 *
 *  - Numbers without digit separators ("1.5", ".02", "6.02e23").
 *  - Variables: up to 15 characters, one word, not starting with a digit
 *    or a point, none of + - * / ^ ( ) < > = : ; ! { } [ ] | , and not
 *    NOT, AND, OR, XOR or a function without arguments (PI, RAN#, RAND).
 *    Case matters ("Rate" and "RATE" are two). ASCII only here.
 *  - + - * / ^ and parentheses: functions first, then ^ (left to right,
 *    its exponent may carry a sign), then * and /, then + and -. A sign
 *    goes before what follows it, so -X^2 is -(X^2). No implied
 *    multiplication: 2X and 2(X) are errors.
 *  - One "=", or none, which means "= 0".
 *  - Functions of the 200LX's Math, Trig, Conv and Prob groups (below),
 *    their names in any case. A name followed by "(" is a function; the
 *    same name without it is a variable, as PMT is in the Guide's leasing
 *    example.
 *  - Comments between two "!", and spaces anywhere between tokens.
 *
 * Functions: ABS ACOS ALOG ANGLE(x,y) ASIN ATAN COMB(x,y) COS DEG EXP
 * EXPM1 FACT FP HMS HR IDIV(x,y) INT INV IP LN LNP1 LOG MAX(x,y) MIN(x,y)
 * MOD(x,y) PERM(x,y) PI RAD RADIUS(x,y) RAN# RAND RND(x,y) SGN SIN SQ
 * SQRT TAN TRN(x,y) XCOORD(r,a) YCOORD(r,a). The trigonometric ones work
 * in the angle mode. */
#ifndef E200_SOLVE_H
#define E200_SOLVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/dec.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_EQ_TEXT_MAX 2279 /* an equation's characters, as on the 200LX */
#define E200_EQ_NAME_MAX 15   /* a variable's */
#define E200_EQ_VARS_MAX 256  /* variables in one equation */

typedef struct e200_eq e200_eq;

/* What evaluating needs besides the values. */
typedef struct {
    e200_dec_angle angle;
    uint64_t *rand_state; /* RAN#'s numbers (calc.h); NULL: RAN# is 0 */
    e200_dec_style style; /* RND(x,16) and TRN(x,16): the display's places */
    int places;
} e200_eq_env;

/* Read `text`. NULL if it breaks the rules or memory runs out, with
 * `*err_at` (when not NULL) the byte where it could not go on. */
e200_eq *e200_eq_compile(const char *text, size_t *err_at);
void e200_eq_free(e200_eq *eq);

/* Its variables, in the order they first appear. */
int e200_eq_var_count(const e200_eq *eq);
const char *e200_eq_var_name(const e200_eq *eq, int i);
/* How many times variable `i` appears. */
int e200_eq_var_uses(const e200_eq *eq, int i);

/* Both sides with `vals` (one per variable). A status from
 * E200_DEC_DIV_ZERO on (e200_dec_failed) means a side has no value. */
e200_dec_status e200_eq_eval(const e200_eq *eq, const e200_dec *vals, const e200_eq_env *env,
                             e200_dec *left, e200_dec *right);

/* The variable that is the whole left side (Y in Y=SIN(X)), or -1. */
int e200_eq_lone_left(const e200_eq *eq);

/* Whether `name` may be a variable. */
bool e200_eq_name_ok(const char *name);

/* ---- Solving --------------------------------------------------------------
 *
 * The Solver first tries to solve directly, by undoing the operations
 * around the unknown when it appears once. Otherwise it searches: secant
 * steps from two guesses, a parabola's lowest point when a step makes
 * things worse, and once the sign of Left - Right changes, secant steps
 * kept inside the bracket, with halving when they stop shrinking it, until
 * the two ends are neighbouring numbers. */

/* The unknown `unknown` worked out directly, the other values as in
 * `vals`. False when it cannot be done that way. */
bool e200_eq_solve_direct(const e200_eq *eq, const e200_dec *vals, const e200_eq_env *env,
                          int unknown, e200_dec *out);

/* The 200LX's four outcomes. */
typedef enum {
    E200_SOLVE_RUNNING,
    E200_SOLVE_ROOT,        /* Left = Right, or the sign changes between
                               neighbouring numbers: an answer */
    E200_SOLVE_EXTREMUM,    /* Left - Right is least there, but not 0: an
                               answer to judge by Left and Right */
    E200_SOLVE_BAD_GUESSES, /* no value at the guesses: "Try again. Bad guesses" */
    E200_SOLVE_NOT_FOUND    /* "Solution not found" */
} e200_solve_result;

/* At most this many evaluations before a search gives up. */
#define E200_SOLVE_MAX_EVALS 800

typedef struct {
    const e200_eq *eq;
    e200_dec *vals; /* the caller's, with the unknown changed as it goes */
    bool (*fn)(void *ctx, e200_dec x, e200_dec *f); /* or a function's zero */
    void *ctx;
    e200_eq_env env;
    int unknown;
    int phase, evals, stall, fixes, shrink_steps;
    e200_dec g1, g2;
    e200_dec a, fa, b, fb; /* the two last points; b the better while
                              hunting, the ends of the bracket after */
    e200_dec bad, good, fgood, vertex, width;
    bool have_vertex, bad_is_a;
    e200_solve_result result;
    e200_dec answer;
} e200_solve;

/* Start a search for `unknown` from guesses g1 and g2 (equal: the Solver
 * makes the second). `vals` must stay until the search ends. */
void e200_solve_start(e200_solve *s, const e200_eq *eq, e200_dec *vals, const e200_eq_env *env,
                      int unknown, e200_dec g1, e200_dec g2);

/* The same for a zero of fn (false where it has no value) rather than an
 * equation. */
void e200_solve_start_fn(e200_solve *s, bool (*fn)(void *ctx, e200_dec x, e200_dec *f), void *ctx,
                         e200_dec g1, e200_dec g2);

/* Go on for at most `evals` evaluations. RUNNING until it ends; then the
 * answer (for ROOT and EXTREMUM) is in `answer` and in vals[unknown]. */
e200_solve_result e200_solve_run(e200_solve *s, int evals);

/* The best value so far, and the two last points with the sign of Left -
 * Right at each (-1, 0, 1; 2 for no value), as the 200LX shows them while
 * it searches. */
e200_dec e200_solve_best(const e200_solve *s);
void e200_solve_points(const e200_solve *s, e200_dec *x1, int *sign1, e200_dec *x2, int *sign2);

#ifdef __cplusplus
}
#endif

#endif
