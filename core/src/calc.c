/* The RPN calculator (calc.h). */
#include "e200/calc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/safefile.h"

#define MANTISSA_DIGITS 12
#define EXPONENT_DIGITS 2

void e200_calc_init(e200_calc *c)
{
    memset(c, 0, sizeof *c);
    c->x = c->y = c->z = c->t = c->last_x = e200_dec_zero;
    for (int i = 0; i < E200_CALC_REGS; i++) c->reg[i] = e200_dec_zero;
    c->lift = true;
    c->style = E200_DEC_FIX;
    c->places = 2;
}

static void push(e200_calc *c)
{
    c->t = c->z;
    c->z = c->y;
    c->y = c->x;
}

static void drop(e200_calc *c)
{
    c->y = c->z;
    c->z = c->t;
}

/* ---- Typing ------------------------------------------------------------- */

/* X from the text typed so far. An exponent with no digits yet counts as
 * none: "1e" and "1e-" are 1. */
static void entry_to_x(e200_calc *c)
{
    char tmp[E200_CALC_ENTRY_MAX];
    snprintf(tmp, sizeof tmp, "%s", c->entry);
    size_t n = strlen(tmp);
    if (n > 0 && tmp[n - 1] == '-' && n > 1) tmp[--n] = '\0';
    if (n > 0 && tmp[n - 1] == 'e') tmp[--n] = '\0';
    e200_dec v;
    if (e200_dec_parse(tmp, &v) == E200_DEC_INVALID) v = e200_dec_zero;
    c->x = v;
}

/* End the number being typed; X already holds it. Anything done with it
 * afterwards makes a typed number push. */
static void finish(e200_calc *c)
{
    if (!c->entering) return;
    c->entering = false;
    c->entry[0] = '\0';
    c->lift = true;
}

static void count_entry(const char *s, int *mant, int *expd, bool *point, bool *has_e)
{
    *mant = *expd = 0;
    *point = *has_e = false;
    for (; *s; s++) {
        if (*s == 'e') *has_e = true;
        else if (*s == '.') *point = true;
        else if (*s >= '0' && *s <= '9') {
            if (*has_e) (*expd)++;
            else (*mant)++;
        }
    }
}

bool e200_calc_type(e200_calc *c, char ch)
{
    bool digit = ch >= '0' && ch <= '9';
    if (!digit && ch != '.' && ch != 'e') return false;
    if (!c->entering) {
        if (c->lift) push(c);
        c->entering = true;
        c->entry[0] = '\0';
    }
    int mant, expd;
    bool point, has_e;
    count_entry(c->entry, &mant, &expd, &point, &has_e);
    size_t n = strlen(c->entry);
    const char *add;
    char one[2] = {ch, '\0'};
    if (digit) {
        if (has_e ? expd >= EXPONENT_DIGITS : mant >= MANTISSA_DIGITS) return false;
        add = one;
    } else if (ch == '.') {
        if (point || has_e) return false;
        add = mant == 0 ? "0." : ".";
    } else {
        if (has_e) return false;
        add = mant == 0 ? "1e" : "e";
    }
    if (n + strlen(add) + 1 > sizeof c->entry) return false;
    memcpy(c->entry + n, add, strlen(add) + 1);
    entry_to_x(c);
    return true;
}

void e200_calc_backspace(e200_calc *c)
{
    if (!c->entering) {
        e200_calc_do(c, E200_CALC_CLEAR_X);
        return;
    }
    size_t n = strlen(c->entry);
    if (n > 0) c->entry[--n] = '\0';
    /* A sign left alone goes with it. */
    if (n == 1 && c->entry[0] == '-') c->entry[--n] = '\0';
    if (n == 0) {
        c->entering = false;
        c->x = e200_dec_zero;
        c->lift = false;
        return;
    }
    entry_to_x(c);
}

/* The sign of the number being typed, or of its exponent once one is
 * typed. */
static void entry_chs(e200_calc *c)
{
    char *e = strchr(c->entry, 'e');
    char *at = e ? e + 1 : c->entry;
    size_t n = strlen(c->entry);
    if (*at == '-') {
        memmove(at, at + 1, strlen(at));
    } else if (n + 2 <= sizeof c->entry) {
        memmove(at + 1, at, strlen(at) + 1);
        *at = '-';
    }
    entry_to_x(c);
}

/* ---- Operations ----------------------------------------------------------- */

static e200_dec_status binary(e200_calc *c, e200_calc_op op)
{
    e200_dec r;
    e200_dec_status s;
    switch (op) {
    case E200_CALC_ADD: s = e200_dec_add(c->y, c->x, &r); break;
    case E200_CALC_SUB: s = e200_dec_sub(c->y, c->x, &r); break;
    case E200_CALC_MUL: s = e200_dec_mul(c->y, c->x, &r); break;
    default: s = e200_dec_div(c->y, c->x, &r); break;
    }
    if (s == E200_DEC_DIV_ZERO || s == E200_DEC_INVALID) return s;
    c->last_x = c->x;
    c->x = r;
    drop(c);
    c->lift = true;
    return s;
}

static e200_dec_status unary(e200_calc *c, e200_calc_op op)
{
    e200_dec r;
    e200_dec_status s;
    if (op == E200_CALC_SQRT)
        s = e200_dec_sqrt(c->x, &r);
    else
        s = e200_dec_div(e200_dec_from_int(1), c->x, &r);
    if (s == E200_DEC_DIV_ZERO || s == E200_DEC_INVALID) return s;
    c->last_x = c->x;
    c->x = r;
    c->lift = true;
    return s;
}

/* X% of Y: Y × X is rounded once, and dividing by 100 only moves the
 * point. */
static e200_dec_status percent(e200_calc *c)
{
    e200_dec r;
    e200_dec_status s = e200_dec_mul(c->y, c->x, &r);
    e200_dec_status s2 = e200_dec_div(r, e200_dec_from_int(100), &r);
    if (s == E200_DEC_OK) s = s2;
    c->last_x = c->x;
    c->x = r;
    c->lift = true;
    return s;
}

/* Put `v` in X as a typed number would arrive. */
static void bring(e200_calc *c, e200_dec v)
{
    if (c->lift) push(c);
    c->x = v;
    c->lift = true;
}

e200_dec_status e200_calc_do(e200_calc *c, e200_calc_op op)
{
    if (op == E200_CALC_CHS && c->entering) {
        entry_chs(c);
        return E200_DEC_OK;
    }
    finish(c);
    switch (op) {
    case E200_CALC_ENTER:
        push(c);
        c->lift = false;
        return E200_DEC_OK;
    case E200_CALC_ADD:
    case E200_CALC_SUB:
    case E200_CALC_MUL:
    case E200_CALC_DIV: return binary(c, op);
    case E200_CALC_PERCENT: return percent(c);
    case E200_CALC_SQRT:
    case E200_CALC_INVERSE: return unary(c, op);
    case E200_CALC_CHS:
        c->x = e200_dec_neg(c->x);
        return E200_DEC_OK;
    case E200_CALC_SWAP: {
        e200_dec t = c->x;
        c->x = c->y;
        c->y = t;
        c->lift = true;
        return E200_DEC_OK;
    }
    case E200_CALC_ROLL_DOWN: {
        e200_dec t = c->x;
        c->x = c->y;
        c->y = c->z;
        c->z = c->t;
        c->t = t;
        c->lift = true;
        return E200_DEC_OK;
    }
    case E200_CALC_LAST_X: bring(c, c->last_x); return E200_DEC_OK;
    case E200_CALC_CLEAR_X:
        c->x = e200_dec_zero;
        c->lift = false;
        return E200_DEC_OK;
    case E200_CALC_CLEAR_STACK:
        c->x = c->y = c->z = c->t = c->last_x = e200_dec_zero;
        c->lift = false;
        return E200_DEC_OK;
    case E200_CALC_CLEAR_REGS:
        for (int i = 0; i < E200_CALC_REGS; i++) c->reg[i] = e200_dec_zero;
        return E200_DEC_OK;
    }
    return E200_DEC_OK;
}

e200_dec_status e200_calc_store(e200_calc *c, int reg, char op)
{
    if (reg < 0 || reg >= E200_CALC_REGS) return E200_DEC_INVALID;
    finish(c);
    e200_dec r = c->x;
    e200_dec_status s = E200_DEC_OK;
    switch (op) {
    case '+': s = e200_dec_add(c->reg[reg], c->x, &r); break;
    case '-': s = e200_dec_sub(c->reg[reg], c->x, &r); break;
    case '*': s = e200_dec_mul(c->reg[reg], c->x, &r); break;
    case '/': s = e200_dec_div(c->reg[reg], c->x, &r); break;
    default: break;
    }
    if (s == E200_DEC_DIV_ZERO || s == E200_DEC_INVALID) return s;
    c->reg[reg] = r;
    c->lift = true;
    return s;
}

e200_dec_status e200_calc_recall(e200_calc *c, int reg)
{
    if (reg < 0 || reg >= E200_CALC_REGS) return E200_DEC_INVALID;
    finish(c);
    bring(c, c->reg[reg]);
    return E200_DEC_OK;
}

/* ---- Keeping it ------------------------------------------------------------- */

static const char *const style_names[] = {"fix", "sci", "eng", "all"};

bool e200_calc_save(const e200_calc *c, const char *path)
{
    if (!path) return false;
    FILE *f = e200_safe_begin(path);
    if (!f) return false;
    char num[E200_DEC_TEXT_MAX];
    bool ok = fprintf(f, "# ESP200 calculator\n") > 0;
    const struct {
        const char *name;
        e200_dec v;
    } stack[] = {{"x", c->x}, {"y", c->y}, {"z", c->z}, {"t", c->t}, {"last", c->last_x}};
    for (size_t i = 0; i < sizeof stack / sizeof stack[0]; i++) {
        e200_dec_to_string(stack[i].v, num, sizeof num);
        ok = ok && fprintf(f, "%s %s\n", stack[i].name, num) > 0;
    }
    for (int i = 0; i < E200_CALC_REGS; i++) {
        e200_dec_to_string(c->reg[i], num, sizeof num);
        ok = ok && fprintf(f, "r%d %s\n", i, num) > 0;
    }
    unsigned st = (unsigned)c->style < 4 ? (unsigned)c->style : 0;
    ok = ok && fprintf(f, "style %s\nplaces %d\n", style_names[st], c->places) > 0;
    return e200_safe_finish(f, path, ok);
}

bool e200_calc_load(e200_calc *c, const char *path)
{
    if (!path || !e200_safe_recover(path)) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    e200_calc in = *c;
    finish(&in);
    char line[128];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *sp = strchr(line, ' ');
        if (line[0] == '#' || !sp) continue;
        *sp = '\0';
        const char *key = line, *val = sp + 1;
        e200_dec v;
        bool num = e200_dec_parse(val, &v) != E200_DEC_INVALID;
        if (num && strcmp(key, "x") == 0) in.x = v;
        else if (num && strcmp(key, "y") == 0) in.y = v;
        else if (num && strcmp(key, "z") == 0) in.z = v;
        else if (num && strcmp(key, "t") == 0) in.t = v;
        else if (num && strcmp(key, "last") == 0) in.last_x = v;
        else if (num && key[0] == 'r' && key[1] >= '0' && key[1] <= '9' && key[2] == '\0')
            in.reg[key[1] - '0'] = v;
        else if (strcmp(key, "places") == 0) {
            int p = atoi(val);
            if (p >= 0 && p <= E200_DEC_PLACES_MAX) in.places = p;
        } else if (strcmp(key, "style") == 0) {
            for (int i = 0; i < 4; i++)
                if (strcmp(val, style_names[i]) == 0) in.style = (e200_dec_style)i;
        }
    }
    bool ok = !ferror(f);
    fclose(f);
    if (ok) *c = in;
    return ok;
}
