/* The abstraction layer's common part: backend lookup, argument checks,
 * sticky status and names. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dm.h"

static const char *const op_names[DM_OP_COUNT] = {
    [DM_ADD] = "add",     [DM_SUB] = "sub",     [DM_MUL] = "mul",     [DM_DIV] = "div",
    [DM_POW] = "pow",     [DM_ATAN2] = "atan2", [DM_REM] = "rem",     [DM_COPY] = "copy",
    [DM_NEG] = "neg",     [DM_ABS] = "abs",     [DM_INV] = "inv",     [DM_SQ] = "sq",
    [DM_SQRT] = "sqrt",   [DM_CBRT] = "cbrt",   [DM_EXP] = "exp",     [DM_EXPM1] = "expm1",
    [DM_EXP10] = "exp10", [DM_LN] = "ln",       [DM_LOG10] = "log10", [DM_LOG1P] = "log1p",
    [DM_SIN] = "sin",     [DM_COS] = "cos",     [DM_TAN] = "tan",     [DM_ASIN] = "asin",
    [DM_ACOS] = "acos",   [DM_ATAN] = "atan",   [DM_SIND] = "sind",   [DM_COSD] = "cosd",
    [DM_TAND] = "tand",   [DM_ASIND] = "asind", [DM_ACOSD] = "acosd", [DM_ATAND] = "atand",
    [DM_SINH] = "sinh",   [DM_COSH] = "cosh",   [DM_TANH] = "tanh",   [DM_FLOOR] = "floor",
    [DM_CEIL] = "ceil",   [DM_TRUNC] = "trunc", [DM_RINT] = "rint",
};

static const char *const round_names[DM_R_COUNT] = {
    "half_even", "half_up", "half_down", "down", "ceiling", "floor", "up",
};

const dm_backend *dm_find(const char *name)
{
    for (int i = 0; dm_backends[i]; i++)
        if (strcmp(dm_backends[i]->name, name) == 0) return dm_backends[i];
    return NULL;
}

int dm_open(dm_ctx *c, const dm_backend *b, int prec, dm_round r)
{
    memset(c, 0, sizeof *c);
    if (!b || prec < 1 || prec > b->max_prec || (int)r < 0 || r >= DM_R_COUNT) return -1;
    if (b->fixed_prec && b->fixed_prec[0]) {
        int ok = 0;
        for (const int *p = b->fixed_prec; *p; p++) ok |= *p == prec;
        if (!ok) return -1;
    }
    c->b = b;
    c->prec = prec;
    c->round = r;
    if (b->open(c) != 0) {
        c->b = NULL;
        return -1;
    }
    return 0;
}

void dm_close(dm_ctx *c)
{
    if (c->b) c->b->close(c);
    c->b = NULL;
}

static int slot_ok(int s) { return s >= 0 && s < DM_SLOTS; }

unsigned dm_parse(dm_ctx *c, int slot, const char *s)
{
    if (!slot_ok(slot)) return DM_F_INVALID;
    unsigned f = c->b->parse(c, slot, s);
    c->status |= f;
    return f;
}

void dm_format(dm_ctx *c, int slot, char *out, size_t cap)
{
    if (!slot_ok(slot)) {
        if (cap) out[0] = 0;
        return;
    }
    c->b->format(c, slot, out, cap);
}

static unsigned run(dm_ctx *c, dm_op op, int dst, int a, int b)
{
    if ((int)op < 0 || op >= DM_OP_COUNT || !slot_ok(dst) || !slot_ok(a) || !slot_ok(b))
        return DM_F_INVALID;
    dm_kind k = c->b->kind(op);
    unsigned f;
    if (k == DM_UNSUPPORTED)
        f = DM_F_UNSUPPORTED;
    else
        f = c->b->op(c, op, dst, a, b);
    c->status |= f;
    return f;
}

unsigned dm_op1(dm_ctx *c, dm_op op, int dst, int a) { return run(c, op, dst, a, a); }
unsigned dm_op2(dm_ctx *c, dm_op op, int dst, int a, int b) { return run(c, op, dst, a, b); }

unsigned dm_quantize(dm_ctx *c, int dst, int a, int places, dm_round r)
{
    if (!slot_ok(dst) || !slot_ok(a)) return DM_F_INVALID;
    if (!c->b->quantize) return DM_F_UNSUPPORTED;
    unsigned f = c->b->quantize(c, dst, a, places, r);
    c->status |= f;
    return f;
}

dm_kind dm_kind_of(const dm_ctx *c, dm_op op) { return c->b->kind(op); }
unsigned dm_get_status(const dm_ctx *c) { return c->status; }
void dm_clear_status(dm_ctx *c) { c->status = 0; }

const char *dm_op_name(dm_op op) { return (int)op >= 0 && op < DM_OP_COUNT ? op_names[op] : "?"; }

int dm_op_from_name(const char *s)
{
    for (int i = 0; i < DM_OP_COUNT; i++)
        if (op_names[i] && strcmp(op_names[i], s) == 0) return i;
    return -1;
}

int dm_op_arity(dm_op op) { return op <= DM_REM ? 2 : 1; }

const char *dm_round_name(dm_round r) { return (int)r >= 0 && r < DM_R_COUNT ? round_names[r] : "?"; }

int dm_round_from_name(const char *s)
{
    for (int i = 0; i < DM_R_COUNT; i++)
        if (strcmp(round_names[i], s) == 0) return i;
    return -1;
}

void dm_sci_string(int neg, const char *digits, long exp, char *out, size_t cap)
{
    /* General Decimal Arithmetic's to-scientific-string of digits x 10^exp. */
    char buf[DM_TEXT_MAX + 64];
    size_t n = strlen(digits), k = 0;
    while (n > 1 && digits[0] == '0') digits++, n--;
    long adj = exp + (long)n - 1;
    if (neg) buf[k++] = '-';
    if (n > DM_TEXT_MAX) n = DM_TEXT_MAX;
    if (exp <= 0 && adj >= -6) {
        if (exp == 0) {
            memcpy(buf + k, digits, n);
            k += n;
        } else if ((long)n > -exp) {
            size_t ip = (size_t)((long)n + exp);
            memcpy(buf + k, digits, ip);
            k += ip;
            buf[k++] = '.';
            memcpy(buf + k, digits + ip, n - ip);
            k += n - ip;
        } else {
            buf[k++] = '0';
            buf[k++] = '.';
            for (long z = 0; z < -exp - (long)n; z++) buf[k++] = '0';
            memcpy(buf + k, digits, n);
            k += n;
        }
    } else {
        buf[k++] = digits[0];
        if (n > 1) {
            buf[k++] = '.';
            memcpy(buf + k, digits + 1, n - 1);
            k += n - 1;
        }
        k += (size_t)snprintf(buf + k, sizeof buf - k, "E%c%ld", adj < 0 ? '-' : '+', adj < 0 ? -adj : adj);
    }
    buf[k] = 0;
    snprintf(out, cap, "%s", buf);
}

/* IEEE ranges for the interchange precisions, decNumber's widest otherwise. */
void dm_default_range(int prec, long *emax, long *emin, int *clamp)
{
    switch (prec) {
    case 7: *emax = 96, *emin = -95, *clamp = 1; break;
    case 16: *emax = 384, *emin = -383, *clamp = 1; break;
    case 34: *emax = 6144, *emin = -6143, *clamp = 1; break;
    default: *emax = 999999, *emin = -999999, *clamp = 0;
    }
}

void dm_plain_to_sci(const char *s, char *out, size_t cap)
{
    int neg = 0;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    if (strncmp(s, "inf", 3) == 0 || strncmp(s, "Inf", 3) == 0) {
        snprintf(out, cap, "%sInfinity", neg ? "-" : "");
        return;
    }
    if (strncmp(s, "nan", 3) == 0 || strncmp(s, "NaN", 3) == 0) {
        snprintf(out, cap, "NaN");
        return;
    }
    char digits[DM_TEXT_MAX];
    size_t k = 0;
    long frac = 0;
    int point = 0;
    for (; (*s >= '0' && *s <= '9') || *s == '.'; s++) {
        if (*s == '.') {
            point = 1;
            continue;
        }
        if (k + 1 < sizeof digits) digits[k++] = *s;
        if (point) frac++;
    }
    digits[k] = 0;
    long e = 0;
    if (*s == 'e' || *s == 'E') e = strtol(s + 1, NULL, 10);
    dm_sci_string(neg, k ? digits : "0", e - frac, out, cap);
}
