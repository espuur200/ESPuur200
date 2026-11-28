/* The calculator's functions timed on the board (CONFIG_ESP200_CALC_BENCH).
 *
 * At start-up, before the editor, each case below is worked out RUNS
 * times and logged with its result and the time of one run:
 *
 *   [e200-calc] OP A [B] -> STATUS VALUE us=MICROSECONDS
 *
 * in the form tests/dec_oracle.c reads and writes, so that
 * tools/calc_bench.py can run the same cases on the desktop and check that
 * the board gives the same digits. The cases are the slow ones: large
 * radians (the reduction by 2/π), arguments near the ends of each range,
 * and the longest series. */
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "port.h"

#include "e200/dec.h"

#if CONFIG_ESP200_CALC_BENCH

static const char *TAG = "e200-calc";

#define RUNS 50

typedef struct {
    const char *op, *a, *b;
} bench_case;

static const bench_case cases[] = {
    {"add", "1.23456789012", "9.87654321098e-5"},
    {"mul", "1.23456789012", "9.87654321098"},
    {"div", "1.23456789012", "9.87654321098"},
    {"sqrt", "2", NULL},
    {"ln", "2", NULL},
    {"ln", "1.00000000001", NULL},
    {"ln", "9.99999999999e99", NULL},
    {"log", "2", NULL},
    {"exp", "1", NULL},
    {"exp", "-230", NULL},
    {"alog", "2.5", NULL},
    {"pow", "2", "10"},
    {"pow", "1.0001", "10000"},
    {"pow", "3.7", "0.5"},
    {"pow", "-2", "1023"},
    {"sin", "1", NULL},
    {"sin", "1e22", NULL},
    {"sin", "9.99999999999e99", NULL},
    {"cos", "0.5", NULL},
    {"tan", "1.5", NULL},
    {"sind", "30", NULL},
    {"sind", "1e99", NULL},
    {"tand", "89.9999999999", NULL},
    {"asind", "0.5", NULL},
    {"acosd", "0.999999999999", NULL},
    {"atand", "1", NULL},
    {"atan", "1e99", NULL},
    {"todeg", "3.14159265359", NULL},
    {"tohms", "2.75833333333", NULL},
    {"fact", "69", NULL},
    {"comb", "400", "200"},
    {"perm", "69", "69"},
    {"polard", "3", "4"},
    {"rectd", "5", "53.1301023542"},
};

typedef e200_dec_status (*fn1)(e200_dec, e200_dec *);
typedef e200_dec_status (*fn2)(e200_dec, e200_dec, e200_dec *);
typedef e200_dec_status (*fna)(e200_dec, e200_dec_angle, e200_dec *);

static const struct {
    const char *name;
    fn1 f;
} one[] = {
    {"ln", e200_dec_ln},    {"exp", e200_dec_exp},     {"log", e200_dec_log},
    {"alog", e200_dec_alog}, {"sqrt", e200_dec_sqrt},  {"todeg", e200_dec_to_deg},
    {"tohms", e200_dec_to_hms}, {"fact", e200_dec_fact},
};

static const struct {
    const char *name;
    fn2 f;
} two[] = {
    {"add", e200_dec_add}, {"mul", e200_dec_mul},   {"div", e200_dec_div},
    {"pow", e200_dec_pow}, {"comb", e200_dec_comb}, {"perm", e200_dec_perm},
};

static const struct {
    const char *name;
    fna f;
} ang[] = {
    {"sin", e200_dec_sin},   {"cos", e200_dec_cos},   {"tan", e200_dec_tan},
    {"asin", e200_dec_asin}, {"acos", e200_dec_acos}, {"atan", e200_dec_atan},
};

/* One run of a case: its status, and the result(s) in r1, r2. */
static e200_dec_status run(const bench_case *c, e200_dec a, e200_dec b, e200_dec *r1,
                           e200_dec *r2)
{
    char base[16];
    snprintf(base, sizeof base, "%s", c->op);
    size_t len = strlen(base);
    e200_dec_angle mode = E200_DEC_RAD;
    for (size_t i = 0; i < sizeof one / sizeof one[0]; i++)
        if (strcmp(c->op, one[i].name) == 0) return one[i].f(a, r1);
    for (size_t i = 0; i < sizeof two / sizeof two[0]; i++)
        if (strcmp(c->op, two[i].name) == 0) return two[i].f(a, b, r1);
    if (len > 1 && (base[len - 1] == 'd' || base[len - 1] == 'g')) {
        mode = base[len - 1] == 'd' ? E200_DEC_DEG : E200_DEC_GRAD;
        base[len - 1] = '\0';
    }
    for (size_t i = 0; i < sizeof ang / sizeof ang[0]; i++)
        if (strcmp(base, ang[i].name) == 0) return ang[i].f(a, mode, r1);
    if (strcmp(base, "polar") == 0) return e200_dec_to_polar(a, b, mode, r1, r2);
    if (strcmp(base, "rect") == 0) return e200_dec_to_rect(a, b, mode, r1, r2);
    return E200_DEC_BAD_INPUT;
}

void port_calc_bench(void)
{
    ESP_LOGI(TAG, "%u cases, %d runs each", (unsigned)(sizeof cases / sizeof cases[0]), RUNS);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const bench_case *c = &cases[i];
        e200_dec a = e200_dec_zero, b = e200_dec_zero, r1 = e200_dec_zero, r2 = e200_dec_zero;
        e200_dec_parse(c->a, &a);
        if (c->b) e200_dec_parse(c->b, &b);
        bool both = strncmp(c->op, "polar", 5) == 0 || strncmp(c->op, "rect", 4) == 0;
        e200_dec_status s = E200_DEC_OK;
        int64_t t0 = esp_timer_get_time();
        for (int k = 0; k < RUNS; k++) s = run(c, a, b, &r1, &r2);
        int64_t us = (esp_timer_get_time() - t0) / RUNS;
        char t1[E200_DEC_TEXT_MAX] = "-", t2[E200_DEC_TEXT_MAX] = "";
        if (!e200_dec_failed(s)) e200_dec_to_string(r1, t1, sizeof t1);
        if (both && !e200_dec_failed(s)) e200_dec_to_string(r2, t2, sizeof t2);
        ESP_LOGI(TAG, "%s %s%s%s -> %d %s%s%s us=%lld", c->op, c->a, c->b ? " " : "",
                 c->b ? c->b : "", (int)s, t1, both ? " " : "", t2, (long long)us);
    }
    ESP_LOGI(TAG, "done");
}

#endif
