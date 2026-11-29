/* Decimal Math abstraction layer for the decimal engine study.
 *
 * A context (dm_ctx) holds one backend at one precision and rounding mode,
 * and DM_SLOTS numbers addressed by index. Every operation writes slot `dst`
 * from slots `a` (and `b`) and returns DM_F_* flags. Values never cross the
 * layer as binary floating point: only as decimal strings.
 *
 * Each backend says, for every operation, whether the library does it
 * itself (DM_NATIVE), the wrapper builds it from the library's own
 * operations (DM_WRAPPER, see generic.c), or it is not available
 * (DM_UNSUPPORTED, and the operation returns DM_F_UNSUPPORTED and leaves
 * `dst` unchanged). Nothing is converted to double behind the caller's
 * back; the "double" backend is binary by design and says so. */
#ifndef DM_H
#define DM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DM_SLOTS 40      /* 0..DM_USER_SLOTS-1 for callers, the rest for generic.c */
#define DM_USER_SLOTS 16
#define DM_TEXT_MAX 1200 /* room for any value as text (a double's exact expansion: up to 767 digits) */

typedef enum {
    /* two operands */
    DM_ADD, DM_SUB, DM_MUL, DM_DIV, DM_POW, DM_ATAN2, DM_REM, /* REM: exact remainder, truncated quotient */
    /* one operand */
    DM_COPY,  /* dst = a rounded to the context (plus) */
    DM_NEG, DM_ABS, DM_INV, DM_SQ, DM_SQRT, DM_CBRT,
    DM_EXP, DM_EXPM1, DM_EXP10, DM_LN, DM_LOG10, DM_LOG1P,
    DM_SIN, DM_COS, DM_TAN, DM_ASIN, DM_ACOS, DM_ATAN, /* radians */
    DM_SIND, DM_COSD, DM_TAND, DM_ASIND, DM_ACOSD, DM_ATAND, /* degrees */
    DM_SINH, DM_COSH, DM_TANH,
    DM_FLOOR, DM_CEIL, DM_TRUNC, DM_RINT, /* RINT: nearest integer, ties to even */
    DM_OP_COUNT
} dm_op;

typedef enum {
    DM_R_HALF_EVEN = 0,
    DM_R_HALF_UP,   /* ties away from zero (decimal arithmetic's ROUND_HALF_UP) */
    DM_R_HALF_DOWN, /* ties toward zero */
    DM_R_DOWN,      /* toward zero */
    DM_R_CEILING,
    DM_R_FLOOR,
    DM_R_UP,        /* away from zero */
    DM_R_COUNT
} dm_round;

enum {
    DM_F_INEXACT = 1u << 0,
    DM_F_ROUNDED = 1u << 1,
    DM_F_OVERFLOW = 1u << 2,
    DM_F_UNDERFLOW = 1u << 3,
    DM_F_SUBNORMAL = 1u << 4,
    DM_F_DIVZERO = 1u << 5,
    DM_F_INVALID = 1u << 6,
    DM_F_CLAMPED = 1u << 7,
    DM_F_DOMAIN = 1u << 8,      /* argument outside the function's real domain */
    DM_F_UNSUPPORTED = 1u << 9, /* the backend has no such operation or context */
    DM_F_NORESULT = 1u << 10    /* the backend gives no value (e200: slot left as it was) */
};

typedef enum { DM_UNSUPPORTED = 0, DM_NATIVE, DM_WRAPPER } dm_kind;

typedef struct dm_ctx dm_ctx;

typedef struct dm_backend {
    const char *name;
    const char *version;
    const char *licence;
    /* Precisions accepted (0-terminated); an empty list means any from 1 to max_prec. */
    const int *fixed_prec;
    int max_prec;
    /* Set up c->state for c->prec and c->round; 0 or -1 if unsupported. */
    int (*open)(dm_ctx *c);
    void (*close)(dm_ctx *c);
    /* Exponent range (adjusted exponents, as decNumber's emax/emin) and clamp, where settable. */
    int (*set_range)(dm_ctx *c, long emax, long emin, int clamp);
    unsigned (*parse)(dm_ctx *c, int slot, const char *s);
    /* Every digit, in scientific string form (decimal arithmetic's to-sci-string). */
    void (*format)(dm_ctx *c, int slot, char *out, size_t cap);
    unsigned (*op)(dm_ctx *c, dm_op op, int dst, int a, int b);
    /* dst = a rounded to `places` decimal places with mode r. */
    unsigned (*quantize)(dm_ctx *c, int dst, int a, int places, dm_round r);
    int (*compare)(dm_ctx *c, int a, int b); /* -1, 0, 1, or 2 when unordered */
    dm_kind (*kind)(dm_op op);
    /* Bytes for one number held in a slot, including memory it points to. */
    size_t (*num_size)(dm_ctx *c, int slot);

    /* Primitives for generic.c; NULL where the backend never needs it. */
    void (*set_work_prec)(dm_ctx *c, int prec); /* precision for following ops, <= max_prec */
    long (*adjexp)(dm_ctx *c, int slot);        /* exponent of the first digit; 0 for zero */
    int (*sign)(dm_ctx *c, int slot);           /* -1, 0, 1, or 2 for NaN */
    int (*is_special)(dm_ctx *c, int slot);     /* NaN or infinity */
} dm_backend;

struct dm_ctx {
    const dm_backend *b;
    int prec;
    dm_round round;
    unsigned status; /* sticky flags since dm_clear_status */
    void *state;
};

/* All backends compiled in, NULL-terminated. */
extern const dm_backend *const dm_backends[];
const dm_backend *dm_find(const char *name);

int dm_open(dm_ctx *c, const dm_backend *b, int prec, dm_round r);
void dm_close(dm_ctx *c);
unsigned dm_parse(dm_ctx *c, int slot, const char *s);
void dm_format(dm_ctx *c, int slot, char *out, size_t cap);
unsigned dm_op1(dm_ctx *c, dm_op op, int dst, int a);
unsigned dm_op2(dm_ctx *c, dm_op op, int dst, int a, int b);
unsigned dm_quantize(dm_ctx *c, int dst, int a, int places, dm_round r);
dm_kind dm_kind_of(const dm_ctx *c, dm_op op);
unsigned dm_get_status(const dm_ctx *c);
void dm_clear_status(dm_ctx *c);

const char *dm_op_name(dm_op op);
int dm_op_from_name(const char *s); /* -1 if unknown */
int dm_op_arity(dm_op op);
const char *dm_round_name(dm_round r);
int dm_round_from_name(const char *s);

/* Wrapper implementations (generic.c) built from a backend's native
 * add/sub/mul/div/sqrt/exp/ln/rint/rem and the primitives above. */
unsigned dm_generic_op(dm_ctx *c, dm_op op, int dst, int a, int b);

/* IEEE decimal32/64/128 ranges (clamp on) for 7, 16 and 34 digits, else +-999999. */
void dm_default_range(int prec, long *emax, long *emin, int *clamp);

/* digits x 10^exp as General Decimal Arithmetic's to-scientific-string. */
void dm_sci_string(int neg, const char *digits, long exp, char *out, size_t cap);
/* "-1.25e3", "0.001", "inf" and the like to to-scientific-string form. */
void dm_plain_to_sci(const char *s, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
