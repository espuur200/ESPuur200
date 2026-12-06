/* The RPN calculator (calc.h). */
#include "e200/calc.h"
#include "e200/solver.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calc_priv.h"
#include "e200/safefile.h"

#define MANTISSA_DIGITS 12
#define EXPONENT_DIGITS 2
#define RAND_START 0x2545F4914F6CDD1DULL

void e200_calc_init(e200_calc *c)
{
    memset(c, 0, sizeof *c);
    c->x = c->y = c->z = c->t = c->last_x = e200_dec_zero;
    for (int i = 0; i < E200_CALC_REGS; i++) c->reg[i] = e200_dec_zero;
    c->lift = true;
    c->style = E200_DEC_FIX;
    c->places = 2;
    c->angle = E200_DEC_DEG;
    c->rand_state = RAND_START;
    for (int i = 0; i < E200_CALC_VARS; i++) c->var[i] = e200_dec_zero;
    c->fresh = true;
    c->screen = E200_CALC_ARITH;
    e200_plot_reset(&c->plot);
    c->cf_pyr = e200_dec_from_int(12);
    c->cf_i = c->stat_x = c->stat_y = e200_dec_zero;
    /* A Dollar to start, so that the currencies show their rates, and 0
     * degrees Celsius. */
    for (int k = 0; k < E200_CONV_KINDS; k++) c->conv_val[k] = e200_dec_zero;
    c->conv_val[E200_CONV_CURRENCY] = e200_dec_from_int(1);
    c->conv_unit[E200_CONV_TEMP] = 1;
    c->conv_kind = E200_CONV_LENGTH;
    c->custom[0] = E200_CALC_CHOICE_HELP;
    e200_currency_defaults(c->cur);
    c->show_stack = c->show_regs = true;
    for (int i = 0; i < E200_BUS_VARS; i++) c->bus[i] = e200_dec_zero;
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < 5; i++) c->tvm[k].v[i] = e200_dec_zero;
        c->tvm[k].pyr = e200_dec_from_int(12);
        c->tvm[k].begin = false;
    }
    for (int i = 0; i < 3; i++) c->date[i] = e200_dec_zero;
    for (int i = 0; i < E200_AM_VARS; i++) c->amort.v[i] = e200_dec_zero;
    c->amort.per_group = 12;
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
    c->fresh = true;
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
    case E200_CALC_POW: s = e200_dec_pow(c->y, c->x, &r); break;
    default: s = e200_dec_div(c->y, c->x, &r); break;
    }
    if (e200_dec_failed(s)) return s;
    c->last_x = c->x;
    c->x = r;
    drop(c);
    c->lift = true;
    return s;
}

/* X as it is shown: rounded to the places of Fix, or to the digits Sci
 * and Eng show. */
e200_dec e200_calc_shown_(const e200_calc *c, e200_dec v)
{
    e200_dec r = v;
    switch (c->style) {
    case E200_DEC_FIX: e200_dec_round_places(v, c->places, &r); break;
    case E200_DEC_SCI:
    case E200_DEC_ENG: r = e200_dec_round_sig(v, c->places + 1); break;
    default: break;
    }
    return r;
}

static e200_dec shown(const e200_calc *c)
{
    return e200_calc_shown_(c, c->x);
}

static e200_dec_status unary(e200_calc *c, e200_calc_op op)
{
    e200_dec r = c->x, x = c->x;
    e200_dec_angle m = c->angle;
    e200_dec_status s = E200_DEC_OK;
    switch (op) {
    case E200_CALC_SQRT: s = e200_dec_sqrt(x, &r); break;
    case E200_CALC_INVERSE: s = e200_dec_div(e200_dec_from_int(1), x, &r); break;
    case E200_CALC_SQUARE: s = e200_dec_mul(x, x, &r); break;
    case E200_CALC_LN: s = e200_dec_ln(x, &r); break;
    case E200_CALC_EXP: s = e200_dec_exp(x, &r); break;
    case E200_CALC_LOG: s = e200_dec_log(x, &r); break;
    case E200_CALC_ALOG: s = e200_dec_alog(x, &r); break;
    case E200_CALC_SIN: s = e200_dec_sin(x, m, &r); break;
    case E200_CALC_COS: s = e200_dec_cos(x, m, &r); break;
    case E200_CALC_TAN: s = e200_dec_tan(x, m, &r); break;
    case E200_CALC_ASIN: s = e200_dec_asin(x, m, &r); break;
    case E200_CALC_ACOS: s = e200_dec_acos(x, m, &r); break;
    case E200_CALC_ATAN: s = e200_dec_atan(x, m, &r); break;
    case E200_CALC_TO_DEG: s = e200_dec_to_deg(x, &r); break;
    case E200_CALC_TO_RAD: s = e200_dec_to_rad(x, &r); break;
    case E200_CALC_TO_HR: s = e200_dec_to_hr(x, &r); break;
    case E200_CALC_TO_HMS: s = e200_dec_to_hms(x, &r); break;
    case E200_CALC_ABS: r = e200_dec_abs(x); break;
    case E200_CALC_IP: r = e200_dec_ip(x); break;
    case E200_CALC_FP: r = e200_dec_fp(x); break;
    case E200_CALC_RND: r = shown(c); break;
    case E200_CALC_FACT: s = e200_dec_fact(x, &r); break;
    default: break;
    }
    if (e200_dec_failed(s)) return s;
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

/* SplitMix64: the next of RAND's numbers, as 12 digits after the point. */
e200_dec e200_calc_random_(uint64_t *state)
{
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    e200_dec r;
    e200_dec_make(false, z % 1000000000000ULL, -12, &r);
    return r;
}

/* A seed from X's digits; zero gives the numbers the calculator starts
 * with. */
static void seed(e200_calc *c)
{
    if (e200_dec_is_zero(c->x)) {
        c->rand_state = RAND_START;
        return;
    }
    uint64_t h = 1469598103934665603ULL; /* FNV-1a over the number */
    uint64_t parts[3] = {c->x.coef, (uint64_t)(uint16_t)c->x.exp, c->x.neg ? 1u : 0u};
    for (int i = 0; i < 3; i++)
        for (int b = 0; b < 8; b++) h = (h ^ ((parts[i] >> (8 * b)) & 0xffu)) * 1099511628211ULL;
    c->rand_state = h;
}

static void bring(e200_calc *c, e200_dec v);

void e200_calc_finish_(e200_calc *c)
{
    finish(c);
}

void e200_calc_bring_(e200_calc *c, e200_dec v)
{
    bring(c, v);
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
    c->fresh = true;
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
    case E200_CALC_DIV:
    case E200_CALC_POW: return binary(c, op);
    case E200_CALC_PERCENT: return percent(c);
    case E200_CALC_SQRT:
    case E200_CALC_INVERSE:
    case E200_CALC_SQUARE:
    case E200_CALC_LN:
    case E200_CALC_EXP:
    case E200_CALC_LOG:
    case E200_CALC_ALOG:
    case E200_CALC_SIN:
    case E200_CALC_COS:
    case E200_CALC_TAN:
    case E200_CALC_ASIN:
    case E200_CALC_ACOS:
    case E200_CALC_ATAN:
    case E200_CALC_TO_DEG:
    case E200_CALC_TO_RAD:
    case E200_CALC_TO_HR:
    case E200_CALC_TO_HMS:
    case E200_CALC_ABS:
    case E200_CALC_IP:
    case E200_CALC_FP:
    case E200_CALC_RND:
    case E200_CALC_FACT: return unary(c, op);
    case E200_CALC_PI: bring(c, e200_dec_pi()); return E200_DEC_OK;
    case E200_CALC_RAND: bring(c, e200_calc_random_(&c->rand_state)); return E200_DEC_OK;
    case E200_CALC_SEED:
        seed(c);
        c->lift = true;
        return E200_DEC_OK;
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
    c->fresh = true;
    e200_dec r = c->x;
    e200_dec_status s = E200_DEC_OK;
    switch (op) {
    case '+': s = e200_dec_add(c->reg[reg], c->x, &r); break;
    case '-': s = e200_dec_sub(c->reg[reg], c->x, &r); break;
    case '*': s = e200_dec_mul(c->reg[reg], c->x, &r); break;
    case '/': s = e200_dec_div(c->reg[reg], c->x, &r); break;
    default: break;
    }
    if (e200_dec_failed(s)) return s;
    c->reg[reg] = r;
    c->lift = true;
    return s;
}

e200_dec_status e200_calc_recall(e200_calc *c, int reg)
{
    if (reg < 0 || reg >= E200_CALC_REGS) return E200_DEC_INVALID;
    finish(c);
    c->fresh = true;
    bring(c, c->reg[reg]);
    return E200_DEC_OK;
}

/* ---- Math's named values ------------------------------------------------- */

static const char *const var_names[E200_CALC_VARS] = {
    "XCOORD", "YCOORD", "RADIUS", "ANGLE", "X", "Y", "Cx,y", "Px,y",
};
/* Their names in the file. */
static const char *const var_keys[E200_CALC_VARS] = {
    "m_xcoord", "m_ycoord", "m_radius", "m_angle", "m_n", "m_k", "m_comb", "m_perm",
};

const char *e200_calc_var_name(e200_calc_var v)
{
    return (unsigned)v < E200_CALC_VARS ? var_names[v] : "";
}

e200_dec_status e200_calc_var_key(e200_calc *c, e200_calc_var v)
{
    if ((unsigned)v >= E200_CALC_VARS) return E200_DEC_BAD_INPUT;
    finish(c);
    bool store = v == E200_CALC_N || v == E200_CALC_K ||
                 (c->fresh && v != E200_CALC_COMB && v != E200_CALC_PERM);
    c->fresh = false;
    if (store) {
        c->var[v] = c->x;
        c->lift = true;
        return E200_DEC_OK;
    }
    e200_dec r1 = e200_dec_zero, r2 = e200_dec_zero;
    e200_dec_status s;
    switch (v) {
    case E200_CALC_XCOORD:
    case E200_CALC_YCOORD:
        s = e200_dec_to_rect(c->var[E200_CALC_RADIUS], c->var[E200_CALC_ANGLE], c->angle, &r1,
                             &r2);
        if (e200_dec_failed(s)) return s;
        c->var[E200_CALC_XCOORD] = r1;
        c->var[E200_CALC_YCOORD] = r2;
        break;
    case E200_CALC_RADIUS:
    case E200_CALC_ANGLE:
        s = e200_dec_to_polar(c->var[E200_CALC_XCOORD], c->var[E200_CALC_YCOORD], c->angle, &r1,
                              &r2);
        if (e200_dec_failed(s)) return s;
        c->var[E200_CALC_RADIUS] = r1;
        c->var[E200_CALC_ANGLE] = r2;
        break;
    case E200_CALC_COMB:
        s = e200_dec_comb(c->var[E200_CALC_N], c->var[E200_CALC_K], &r1);
        if (e200_dec_failed(s)) return s;
        c->var[v] = r1;
        break;
    default:
        s = e200_dec_perm(c->var[E200_CALC_N], c->var[E200_CALC_K], &r1);
        if (e200_dec_failed(s)) return s;
        c->var[v] = r1;
        break;
    }
    bring(c, c->var[v]);
    return s;
}

/* ---- Keeping it ------------------------------------------------------------- */

static const char *const style_names[] = {"fix", "sci", "eng", "all"};
static const char *const angle_names[] = {"deg", "rad", "grad"};
static const char *const screen_names[] = {"arith",  "math",  "bus",  "tvm",  "date",
                                           "solver", "cflow", "stat", "conv", "custom"};
#define SCREENS 10
static const char *const model_names[] = {"linear", "log", "exp", "power"};
static const char *const stat_views[] = {"edit", "stats", "fcast", "sums"};
static const char *const bus_keys[E200_BUS_VARS] = {
    "old", "new", "chg", "total", "part", "ptotal", "cost", "price", "markup", "margin",
};
static const char *const tvm_keys[5] = {"n", "i", "pv", "pmt", "fv"};
static const char *const date_keys[3] = {"date1", "date2", "ddays"};
/* The order the dates were saved in (dec.h): they are numbers, so a file
 * from before Setup's date format changed is read in its own order. */
static const char *const order_names[3] = {"ymd", "dmy", "mdy"};

/* The index of `key` in `names`, or -1. */
static int name_index(const char *const *names, int count, const char *key)
{
    for (int i = 0; i < count; i++)
        if (strcmp(key, names[i]) == 0) return i;
    return -1;
}

bool e200_calc_save(const e200_calc *c, const char *path)
{
    if (!path) return false;
    FILE *f = e200_safe_begin(path);
    if (!f) return false;
    char num[E200_DEC_TEXT_MAX];
    bool ok = fprintf(f, "# ESPuur200 calculator\n") > 0;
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
    unsigned an = (unsigned)c->angle < 3 ? (unsigned)c->angle : 0;
    ok = ok && fprintf(f, "angle %s\nrand %016" PRIx64 "\n", angle_names[an], c->rand_state) > 0;
    for (int i = 0; i < E200_CALC_VARS; i++) {
        e200_dec_to_string(c->var[i], num, sizeof num);
        ok = ok && fprintf(f, "%s %s\n", var_keys[i], num) > 0;
    }
    unsigned sc = (unsigned)c->screen < SCREENS ? (unsigned)c->screen : 0;
    /* The amortization is not kept: TVM comes back on its main screen. */
    int view = c->tvm_view == E200_TVM_ICONV ? 1 : 0;
    ok = ok && fprintf(f, "screen %s\npage %d\nstack %s\nregs %s\nbuspage %d\ncase %d\nview %s\n",
                       screen_names[sc], c->math_page, c->show_stack ? "on" : "off",
                       c->show_regs ? "on" : "off", c->bus_page, c->tvm_case + 1,
                       view ? "iconv" : "main") > 0;
    for (int i = 0; i < E200_BUS_VARS; i++) {
        e200_dec_to_string(c->bus[i], num, sizeof num);
        ok = ok && fprintf(f, "bus_%s %s\n", bus_keys[i], num) > 0;
    }
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < 5; i++) {
            e200_dec_to_string(c->tvm[k].v[i], num, sizeof num);
            ok = ok && fprintf(f, "tvm%d_%s %s\n", k + 1, tvm_keys[i], num) > 0;
        }
        e200_dec_to_string(c->tvm[k].pyr, num, sizeof num);
        ok = ok && fprintf(f, "tvm%d_pyr %s\ntvm%d_mode %s\n", k + 1, num, k + 1,
                           c->tvm[k].begin ? "begin" : "end") > 0;
    }
    ok = ok && fprintf(f, "date_order %s\n", order_names[e200_dec_date_order()]) > 0;
    for (int i = 0; i < 3; i++) {
        e200_dec_to_string(c->date[i], num, sizeof num);
        ok = ok && fprintf(f, "%s %s\n", date_keys[i], num) > 0;
    }
    ok = ok && fprintf(f, "solveview %s\nsolverow %d\n",
                       c->solve_calc ? "calc" : c->plot_open ? "plot" : "catalog",
                       c->solve_row) > 0;
    const struct {
        const char *name;
        e200_dec v;
    } plot[] = {{"plot_xmin", c->plot.xmin}, {"plot_xmax", c->plot.xmax},
                {"plot_ymin", c->plot.ymin}, {"plot_ymax", c->plot.ymax}};
    for (size_t i = 0; i < sizeof plot / sizeof plot[0]; i++) {
        e200_dec_to_string(plot[i].v, num, sizeof num);
        ok = ok && fprintf(f, "%s %s\n", plot[i].name, num) > 0;
    }
    ok = ok && fprintf(f, "plot_res %d\n", c->plot.res) > 0;
    const struct {
        const char *name;
        e200_dec v;
    } more[] = {{"cf_pyr", c->cf_pyr}, {"cf_i", c->cf_i}, {"stat_x", c->stat_x},
                {"stat_y", c->stat_y}};
    for (size_t i = 0; i < sizeof more / sizeof more[0]; i++) {
        e200_dec_to_string(more[i].v, num, sizeof num);
        ok = ok && fprintf(f, "%s %s\n", more[i].name, num) > 0;
    }
    ok = ok && fprintf(f, "custom %d %d %d %d %d %d %d %d %d %d\nstartup %d\n", c->custom[0],
                       c->custom[1], c->custom[2], c->custom[3], c->custom[4], c->custom[5],
                       c->custom[6], c->custom[7], c->custom[8], c->custom[9], c->startup) > 0;
    ok = ok && fprintf(f, "conv_kind %d\ncur_edit %s\ncur_row %d\n", c->conv_kind,
                       c->cur_edit ? "on" : "off", c->cur_row) > 0;
    for (int k = 0; k < E200_CONV_KINDS; k++) {
        e200_dec_to_string(c->conv_val[k], num, sizeof num);
        ok = ok && fprintf(f, "conv%d %s %d %d\n", k, num, c->conv_unit[k], c->conv_page[k]) > 0;
    }
    for (int i = 0; i < E200_CURRENCIES; i++) {
        e200_dec_to_string(c->cur[i].rate, num, sizeof num);
        ok = ok && fprintf(f, "cur%d %s %s\n", i, num, c->cur[i].name) > 0;
        e200_dec_to_string(c->cur[i].fetched, num, sizeof num);
        ok = ok && fprintf(f, "curx%d %s %d %s\n", i, c->cur[i].code[0] ? c->cur[i].code : "-",
                           c->cur[i].typed ? 1 : 0, num) > 0;
    }
    if (c->fx_date[0])
        ok = ok && fprintf(f, "fx_date %s\nfx_time %" PRId64 "\nfx_source %s\n", c->fx_date,
                           c->fx_time, c->fx_ecb ? "ecb" : "other") > 0;
    ok = ok && fprintf(f, "stat_vars %d\nstat_dev %s\nstat_model %s\nstat_view %s\n",
                       c->stat_two ? 2 : 1, c->stat_popul ? "popul" : "sample",
                       model_names[(unsigned)c->stat_model < 4 ? c->stat_model : 0],
                       stat_views[(unsigned)c->stat_view < 4 ? c->stat_view : 0]) > 0;
    if (c->plot.xvar[0]) ok = ok && fprintf(f, "plot_xvar %s\n", c->plot.xvar) > 0;
    for (int i = 0; c->solver && i < e200_solver_values(c->solver); i++) {
        e200_dec_to_string(e200_solver_value_get(c->solver, i), num, sizeof num);
        ok = ok && fprintf(f, "sv %s %s\n", e200_solver_value_name(c->solver, i), num) > 0;
    }
    return e200_safe_finish(f, path, ok);
}

static int var_index(const char *key)
{
    for (int i = 0; i < E200_CALC_VARS; i++)
        if (strcmp(key, var_keys[i]) == 0) return i;
    return -1;
}

bool e200_calc_load(e200_calc *c, const char *path)
{
    if (!path || !e200_safe_recover(path)) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    e200_calc in = *c;
    finish(&in);
    e200_date_order saved_order = E200_DATE_YMD; /* files from before it was kept */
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
        else if (num && var_index(key) >= 0)
            in.var[var_index(key)] = v;
        else if (strcmp(key, "places") == 0) {
            int p = atoi(val);
            if (p >= 0 && p <= E200_DEC_PLACES_MAX) in.places = p;
        } else if (strcmp(key, "style") == 0) {
            for (int i = 0; i < 4; i++)
                if (strcmp(val, style_names[i]) == 0) in.style = (e200_dec_style)i;
        } else if (strcmp(key, "angle") == 0) {
            for (int i = 0; i < 3; i++)
                if (strcmp(val, angle_names[i]) == 0) in.angle = (e200_dec_angle)i;
        } else if (strcmp(key, "screen") == 0) {
            int k = name_index(screen_names, SCREENS, val);
            in.screen = k >= 0 ? (e200_calc_screen)k : E200_CALC_ARITH;
        } else if (strcmp(key, "buspage") == 0) {
            in.bus_page = atoi(val) == 1 ? 1 : 0;
        } else if (strcmp(key, "case") == 0) {
            in.tvm_case = atoi(val) == 2 ? 1 : 0;
        } else if (strcmp(key, "view") == 0) {
            in.tvm_view = strcmp(val, "iconv") == 0 ? E200_TVM_ICONV : E200_TVM_MAIN;
        } else if (num && strncmp(key, "bus_", 4) == 0 &&
                   name_index(bus_keys, E200_BUS_VARS, key + 4) >= 0) {
            in.bus[name_index(bus_keys, E200_BUS_VARS, key + 4)] = v;
        } else if (strncmp(key, "tvm", 3) == 0 && (key[3] == '1' || key[3] == '2') &&
                   key[4] == '_') {
            e200_tvm *t = &in.tvm[key[3] - '1'];
            const char *what = key + 5;
            if (num && strcmp(what, "pyr") == 0) t->pyr = v;
            else if (strcmp(what, "mode") == 0) t->begin = strcmp(val, "begin") == 0;
            else if (num && name_index(tvm_keys, 5, what) >= 0) t->v[name_index(tvm_keys, 5, what)] = v;
        } else if (strcmp(key, "date_order") == 0) {
            int k = name_index(order_names, 3, val);
            if (k >= 0) saved_order = (e200_date_order)k;
        } else if (num && name_index(date_keys, 3, key) >= 0) {
            in.date[name_index(date_keys, 3, key)] = v;
        } else if (strcmp(key, "page") == 0) {
            int p = atoi(val);
            if (p >= 0 && p < E200_CALC_MATH_PAGES) in.math_page = p;
        } else if (strcmp(key, "stack") == 0 || strcmp(key, "regs") == 0) {
            bool on = strcmp(val, "off") != 0;
            if (key[0] == 's') in.show_stack = on;
            else in.show_regs = on;
        } else if (strcmp(key, "solveview") == 0) {
            in.solve_calc = strcmp(val, "calc") == 0;
            in.plot_open = strcmp(val, "plot") == 0;
        } else if (num && strcmp(key, "plot_xmin") == 0) {
            in.plot.xmin = v;
        } else if (num && strcmp(key, "plot_xmax") == 0) {
            in.plot.xmax = v;
        } else if (num && strcmp(key, "plot_ymin") == 0) {
            in.plot.ymin = v;
        } else if (num && strcmp(key, "plot_ymax") == 0) {
            in.plot.ymax = v;
        } else if (num && strcmp(key, "cf_pyr") == 0) {
            in.cf_pyr = v;
        } else if (num && strcmp(key, "cf_i") == 0) {
            in.cf_i = v;
        } else if (num && strcmp(key, "stat_x") == 0) {
            in.stat_x = v;
        } else if (num && strcmp(key, "stat_y") == 0) {
            in.stat_y = v;
        } else if (strcmp(key, "custom") == 0) {
            int k[E200_CALC_CUSTOM_KEYS];
            if (sscanf(val, "%d %d %d %d %d %d %d %d %d %d", &k[0], &k[1], &k[2], &k[3], &k[4], &k[5],
                       &k[6], &k[7], &k[8], &k[9]) == E200_CALC_CUSTOM_KEYS)
                for (int i = 0; i < E200_CALC_CUSTOM_KEYS; i++) in.custom[i] = k[i] >= 0 ? k[i] : 0;
        } else if (strcmp(key, "startup") == 0) {
            int k = atoi(val);
            in.startup = k >= 0 ? k : 0;
        } else if (strcmp(key, "conv_kind") == 0) {
            int k = atoi(val);
            if (k >= 0 && k < E200_CONV_KINDS) in.conv_kind = k;
        } else if (strcmp(key, "cur_edit") == 0) {
            in.cur_edit = strcmp(val, "on") == 0;
        } else if (strcmp(key, "cur_row") == 0) {
            int r = atoi(val);
            if (r >= 0 && r < E200_CURRENCIES) in.cur_row = r;
        } else if (strncmp(key, "conv", 4) == 0 && key[4] >= '0' && key[4] < '0' + E200_CONV_KINDS &&
                   key[5] == '\0') {
            /* "VALUE UNIT PAGE" */
            int k = key[4] - '0', unit = 0, page = 0;
            char vs[E200_DEC_TEXT_MAX + 1];
            e200_dec cv;
            if (sscanf(val, "%32s %d %d", vs, &unit, &page) == 3 &&
                !e200_dec_failed(e200_dec_parse(vs, &cv))) {
                int n = k == E200_CONV_CURRENCY ? E200_CURRENCIES : e200_conv_units((e200_conv_kind)k);
                in.conv_val[k] = cv;
                if (unit >= 0 && unit < n) in.conv_unit[k] = unit;
                if (page >= 0 && page < 3) in.conv_page[k] = page;
            }
        } else if (strncmp(key, "curx", 4) == 0 && key[4] >= '0' && key[4] <= '9') {
            /* "CODE TYPED FETCHED" */
            int i = atoi(key + 4), typed = 0;
            char code[8], fs[E200_DEC_TEXT_MAX + 1];
            e200_dec fv;
            if (i >= 0 && i < E200_CURRENCIES &&
                sscanf(val, "%7s %d %32s", code, &typed, fs) == 3 &&
                !e200_dec_failed(e200_dec_parse(fs, &fv))) {
                in.cur[i].code[0] = '\0';
                if (strlen(code) == 3) memcpy(in.cur[i].code, code, 4);
                in.cur[i].typed = typed != 0;
                in.cur[i].fetched = fv;
            }
        } else if (strcmp(key, "fx_date") == 0) {
            snprintf(in.fx_date, sizeof in.fx_date, "%s", val);
        } else if (strcmp(key, "fx_source") == 0) {
            in.fx_ecb = strcmp(val, "ecb") == 0;
        } else if (strcmp(key, "fx_time") == 0) {
            in.fx_time = (int64_t)strtoll(val, NULL, 10);
        } else if (strncmp(key, "cur", 3) == 0 && key[3] >= '0' && key[3] <= '9') {
            /* "RATE NAME" (the name may have spaces, or be none) */
            int i = atoi(key + 3);
            const char *gap = strchr(val, ' ');
            char vs[E200_DEC_TEXT_MAX + 1];
            size_t n = gap ? (size_t)(gap - val) : strlen(val);
            e200_dec rate;
            if (i >= 0 && i < E200_CURRENCIES && n < sizeof vs) {
                memcpy(vs, val, n);
                vs[n] = '\0';
                if (!e200_dec_failed(e200_dec_parse(vs, &rate))) {
                    in.cur[i].rate = rate;
                    snprintf(in.cur[i].name, sizeof in.cur[i].name, "%s", gap ? gap + 1 : "");
                }
            }
        } else if (strcmp(key, "stat_vars") == 0) {
            in.stat_two = atoi(val) == 2;
        } else if (strcmp(key, "stat_dev") == 0) {
            in.stat_popul = strcmp(val, "popul") == 0;
        } else if (strcmp(key, "stat_model") == 0) {
            int k = name_index(model_names, 4, val);
            if (k >= 0) in.stat_model = k;
        } else if (strcmp(key, "stat_view") == 0) {
            int k = name_index(stat_views, 4, val);
            if (k >= 0) in.stat_view = (e200_stat_view)k;
        } else if (strcmp(key, "plot_res") == 0) {
            int r = atoi(val);
            if (r >= 1 && r <= E200_PLOT_RES_MAX) in.plot.res = r;
        } else if (strcmp(key, "plot_xvar") == 0) {
            if (e200_eq_name_ok(val)) snprintf(in.plot.xvar, sizeof in.plot.xvar, "%s", val);
        } else if (strcmp(key, "solverow") == 0) {
            int r = atoi(val);
            in.solve_row = r >= 0 ? r : 0;
        } else if (strcmp(key, "sv") == 0 && c->solver) {
            char name[E200_EQ_NAME_MAX + 2];
            const char *gap = strchr(val, ' ');
            e200_dec sv;
            if (gap && (size_t)(gap - val) <= E200_EQ_NAME_MAX &&
                !e200_dec_failed(e200_dec_parse(gap + 1, &sv))) {
                memcpy(name, val, (size_t)(gap - val));
                name[gap - val] = '\0';
                e200_solver_set(c->solver, name, sv);
            }
        } else if (strcmp(key, "rand") == 0) {
            char *end;
            unsigned long long rv = strtoull(val, &end, 16);
            if (end != val && *end == '\0') in.rand_state = (uint64_t)rv;
        }
    }
    bool ok = !ferror(f);
    fclose(f);
    /* The two dates into the order in use now (DDAYS is days). */
    for (int i = 0; i < 2; i++)
        if (!e200_dec_is_zero(in.date[i]))
            in.date[i] = e200_dec_date_reorder(in.date[i], saved_order);
    if (ok) *c = in;
    return ok;
}
