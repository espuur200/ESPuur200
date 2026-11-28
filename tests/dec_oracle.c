/* The decimal functions for tools/dec_check.py: one case a line on stdin,
 * "OP A [B]", and its result on stdout, "STATUS VALUE" (the value with
 * every digit, as e200_dec_to_string writes it; "-" when there is none).
 * Angles are in radians unless OP ends in "d" (degrees) or "g" (grads). */
#include <stdio.h>
#include <string.h>

#include "e200/dec.h"

typedef e200_dec_status (*fn1)(e200_dec, e200_dec *);
typedef e200_dec_status (*fn2)(e200_dec, e200_dec, e200_dec *);
typedef e200_dec_status (*fna)(e200_dec, e200_dec_angle, e200_dec *);

static const struct {
    const char *name;
    fn1 f;
} one[] = {
    {"ln", e200_dec_ln},       {"exp", e200_dec_exp},     {"log", e200_dec_log},
    {"alog", e200_dec_alog},   {"lnp1", e200_dec_lnp1},   {"expm1", e200_dec_expm1},
    {"sqrt", e200_dec_sqrt},   {"todeg", e200_dec_to_deg}, {"torad", e200_dec_to_rad},
    {"tohr", e200_dec_to_hr},  {"tohms", e200_dec_to_hms}, {"fact", e200_dec_fact},
};

static const struct {
    const char *name;
    fn2 f;
} two[] = {
    {"add", e200_dec_add},   {"sub", e200_dec_sub},   {"mul", e200_dec_mul},
    {"div", e200_dec_div},   {"pow", e200_dec_pow},   {"comb", e200_dec_comb},
    {"perm", e200_dec_perm},
};

static const struct {
    const char *name;
    fna f;
} ang[] = {
    {"sin", e200_dec_sin},   {"cos", e200_dec_cos},   {"tan", e200_dec_tan},
    {"asin", e200_dec_asin}, {"acos", e200_dec_acos}, {"atan", e200_dec_atan},
};

int main(void)
{
    char line[256];
    while (fgets(line, sizeof line, stdin)) {
        char op[16], sa[64], sb[64];
        int n = sscanf(line, "%15s %63s %63s", op, sa, sb);
        e200_dec a = e200_dec_zero, b = e200_dec_zero, r = e200_dec_zero, r2 = e200_dec_zero;
        if (n < 2 || e200_dec_failed(e200_dec_parse(sa, &a)) ||
            (n == 3 && e200_dec_failed(e200_dec_parse(sb, &b)))) {
            printf("bad -\n");
            continue;
        }
        e200_dec_status s = E200_DEC_BAD_INPUT;
        bool both = false;
        size_t len = strlen(op);
        e200_dec_angle mode = E200_DEC_RAD;
        char base[16];
        snprintf(base, sizeof base, "%s", op);
        if (len > 1 && (op[len - 1] == 'd' || op[len - 1] == 'g')) {
            mode = op[len - 1] == 'd' ? E200_DEC_DEG : E200_DEC_GRAD;
            base[len - 1] = '\0';
        }
        bool found = false;
        for (size_t i = 0; i < sizeof one / sizeof one[0] && !found; i++)
            if (strcmp(op, one[i].name) == 0) s = one[i].f(a, &r), found = true;
        for (size_t i = 0; i < sizeof two / sizeof two[0] && !found; i++)
            if (strcmp(op, two[i].name) == 0) s = two[i].f(a, b, &r), found = true;
        for (size_t i = 0; i < sizeof ang / sizeof ang[0] && !found; i++)
            if (strcmp(base, ang[i].name) == 0) s = ang[i].f(a, mode, &r), found = true;
        if (!found && (strcmp(base, "polar") == 0 || strcmp(base, "rect") == 0)) {
            s = base[0] == 'p' ? e200_dec_to_polar(a, b, mode, &r, &r2)
                               : e200_dec_to_rect(a, b, mode, &r, &r2);
            both = found = true;
        }
        if (!found) {
            printf("bad -\n");
            continue;
        }
        char t1[E200_DEC_TEXT_MAX], t2[E200_DEC_TEXT_MAX];
        if (e200_dec_failed(s)) {
            printf("%d -\n", (int)s);
            continue;
        }
        e200_dec_to_string(r, t1, sizeof t1);
        if (both) {
            e200_dec_to_string(r2, t2, sizeof t2);
            printf("%d %s %s\n", (int)s, t1, t2);
        } else {
            printf("%d %s\n", (int)s, t1);
        }
    }
    return 0;
}
