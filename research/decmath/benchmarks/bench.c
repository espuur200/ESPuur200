/* Latency of each operation on each backend, timed call by call.
 *
 * For every profile (backend, precision) and operation, eight inputs (and
 * seven second operands) are parsed into slots before timing; the timed
 * loop then cycles through them, writing slot 15, with nothing else in the
 * loop but the two counter reads. The counter's own cost (the median of
 * empty reads) is taken off each sample. A second, untimed-per-call pass
 * over the same calls gives the throughput. Results go out as CSV after
 * the loop. The calls go through function pointers into other translation
 * units, so the compiler cannot drop them.
 *
 * Datasets: "typical" (numbers as typed on a calculator), "full" (the same
 * magnitudes with every digit of the precision filled), "extreme" (known
 * slow or hard cases, where defined). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bench.h"

typedef struct {
    const char *name;
    int op;     /* dm_op, or -1 parse, -2 format */
    int slow;
    int int_b;  /* second operand must stay whole */
    const char *a[8];
    const char *b[7];
    const char *xa[8]; /* extreme, NULL-terminated */
    const char *xb[8];
} spec;

#define POS {"2", "3.5", "0.1", "123.45", "7", "1.05", "42", "0.0625"}
#define POS_B {"3", "0.2", "7", "1.5", "9", "2", "0.3"}

static const spec specs[] = {
    {"parse", -1, 0, 0, POS, POS_B, {0}, {0}},
    {"format", -2, 0, 0, POS, POS_B, {0}, {0}},
    {"copy", DM_COPY, 0, 0, POS, POS_B, {0}, {0}},
    {"add", DM_ADD, 0, 0, POS, POS_B, {"1e20", "9.99999999999", 0}, {"1e-20", "1e-11", 0}},
    {"sub", DM_SUB, 0, 0, POS, POS_B, {"1.00000000001", 0}, {"0.99999999999", 0}},
    {"mul", DM_MUL, 0, 0, POS, POS_B, {"9.99999999999", 0}, {"9.99999999999", 0}},
    {"div", DM_DIV, 0, 0, POS, POS_B, {"1", "2", 0}, {"3", "7", 0}},
    {"inv", DM_INV, 0, 0, POS, POS_B, {"3", "7", 0}, {0}},
    {"sqrt", DM_SQRT, 0, 0, POS, POS_B, {"2", "9.99e98", "1e-98", 0}, {0}},
    {"pow_int", DM_POW, 1, 1, POS, {"10", "2", "-3", "5", "12", "3", "-2"}, {"1.000001", 0}, {"999", 0}},
    {"pow", DM_POW, 1, 0, {"1.05", "2", "10", "0.5", "3", "1.000001", "7", "1.5"},
     {"10.5", "0.5", "-2.5", "3.3", "2.5", "1000000.5", "1.5"}, {"1.000001", 0}, {"1000000.1", 0}},
    {"exp", DM_EXP, 1, 0, {"1", "2.5", "-1", "0.5", "10", "-3", "0.01", "5"}, POS_B, {"227", "-227", 0}, {0}},
    {"expm1", DM_EXPM1, 1, 0, {"1e-5", "0.01", "-0.3", "0.5", "2", "-1e-9", "0.001", "1e-10"}, POS_B, {"1e-30", 0}, {0}},
    {"ln", DM_LN, 1, 0, POS, POS_B, {"1.000000000001", "9.99e98", 0}, {0}},
    {"log10", DM_LOG10, 1, 0, POS, POS_B, {"1.000000000001", 0}, {0}},
    {"log1p", DM_LOG1P, 1, 0, {"1e-5", "0.01", "-0.3", "0.5", "2", "-1e-9", "0.001", "1e-10"}, POS_B, {"1e-30", 0}, {0}},
    {"sin", DM_SIN, 1, 0, {"0.5", "1", "2", "3", "0.1", "1.5", "6", "0.7853"}, POS_B, {"1e22", "1e50", 0}, {0}},
    {"cos", DM_COS, 1, 0, {"0.5", "1", "2", "3", "0.1", "1.5", "6", "0.7853"}, POS_B, {"1e22", 0}, {0}},
    {"tan", DM_TAN, 1, 0, {"0.5", "1", "2", "3", "0.1", "1.5", "6", "0.7853"}, POS_B, {"1.5707963267949", 0}, {0}},
    {"asin", DM_ASIN, 1, 0, {"0.5", "0.1", "-0.3", "0.9", "0.25", "0.75", "-0.6", "0.05"}, POS_B, {"0.999999999999", 0}, {0}},
    {"acos", DM_ACOS, 1, 0, {"0.5", "0.1", "-0.3", "0.9", "0.25", "0.75", "-0.6", "0.05"}, POS_B, {"0.999999999999", 0}, {0}},
    {"atan", DM_ATAN, 1, 0, POS, POS_B, {"1e50", 0}, {0}},
    {"atan2", DM_ATAN2, 1, 0, POS, {"3", "-0.2", "7", "-1.5", "9", "2", "-0.3"}, {0}, {0}},
    {"sind", DM_SIND, 1, 0, {"30", "45", "60", "89.9", "120", "17.5", "270", "1"}, POS_B, {"89.999999", "360000000030", 0}, {0}},
    {"cosd", DM_COSD, 1, 0, {"30", "45", "60", "89.9", "120", "17.5", "270", "1"}, POS_B, {"89.999999", 0}, {0}},
    {"tand", DM_TAND, 1, 0, {"30", "45", "60", "89.9", "120", "17.5", "275", "1"}, POS_B, {"89.999999", 0}, {0}},
};

typedef struct {
    const char *backend;
    int prec;
    dm_round round;
} profile;

static const profile profiles[] = {
    {"e200", 12, DM_R_HALF_UP},    {"double", 16, DM_R_HALF_EVEN},  {"decnumber", 12, DM_R_HALF_UP},
    {"decnumber", 16, DM_R_HALF_EVEN}, {"decnumber", 34, DM_R_HALF_EVEN}, {"intel64", 16, DM_R_HALF_EVEN},
    {"intel128", 34, DM_R_HALF_EVEN}, {"mpdec", 16, DM_R_HALF_EVEN}, {"mpdec", 34, DM_R_HALF_EVEN},
    {"mapm", 16, DM_R_HALF_UP},    {"mapm", 34, DM_R_HALF_UP},
};

#define MAXS 4000
static uint32_t samples[MAXS];
static char text[8][DM_TEXT_MAX], textb[7][DM_TEXT_MAX];

static int cmp_u32(const void *x, const void *y)
{
    uint32_t a = *(const uint32_t *)x, b = *(const uint32_t *)y;
    return a < b ? -1 : a > b;
}

/* `s` with its mantissa filled to `prec` significant digits (fixed seed). */
static void fill(const char *s, int prec, char *out, size_t cap, uint32_t *seed)
{
    size_t k = 0;
    int sig = 0, started = 0, point = 0;
    const char *e = s;
    while (*e && *e != 'e' && *e != 'E') e++;
    for (const char *p = s; p < e && k + 2 < cap; p++) {
        if (*p == '.') point = 1;
        if (*p >= '1' && *p <= '9') started = 1;
        if (*p >= '0' && *p <= '9' && started) sig++;
        out[k++] = *p;
    }
    if (!point && k + 2 < cap) out[k++] = '.';
    while (sig < prec && k + 2 < cap) {
        *seed = *seed * 1664525u + 1013904223u;
        out[k++] = (char)('0' + (*seed >> 24) % 10);
        sig++;
    }
    snprintf(out + k, cap - k, "%s", e);
}

static double ticks_us(uint64_t t) { return (double)t / bench_ticks_per_us(); }

static int run_case(const profile *pf, const spec *sp, const char *dataset, const bench_cfg *cfg)
{
    dm_ctx c;
    char line[512];
    const dm_backend *b = dm_find(pf->backend);
    if (!b || dm_open(&c, b, pf->prec, pf->round) != 0) return 0;
    int na = 0, nb = 0;
    uint32_t seed = 12345;
    for (int i = 0; i < 8; i++) {
        const char *src = !strcmp(dataset, "extreme") ? sp->xa[i] : sp->a[i];
        if (!src) break;
        if (!strcmp(dataset, "full")) fill(src, pf->prec, text[i], sizeof text[i], &seed);
        else snprintf(text[i], sizeof text[i], "%s", src);
        na++;
    }
    for (int i = 0; i < 7; i++) {
        const char *src = !strcmp(dataset, "extreme") ? sp->xb[i] : sp->b[i];
        if (!src) break;
        if (!strcmp(dataset, "full") && !sp->int_b) fill(src, pf->prec, textb[i], sizeof textb[i], &seed);
        else snprintf(textb[i], sizeof textb[i], "%s", src);
        nb++;
    }
    if (na == 0) {
        dm_close(&c);
        return 0;
    }
    if (nb == 0) snprintf(textb[nb++], sizeof textb[0], "1");
    unsigned f = 0;
    for (int i = 0; i < na; i++) f |= dm_parse(&c, i, text[i]);
    for (int i = 0; i < nb; i++) f |= dm_parse(&c, 8 + i, textb[i]);
    unsigned pf_in = f;
    if (sp->op >= 0 && dm_kind_of(&c, (dm_op)sp->op) == DM_UNSUPPORTED) {
        snprintf(line, sizeof line, "%s,%d,%s,%s,0,,,,,,,,,unsupported", pf->backend, pf->prec, sp->name, dataset);
        bench_emit(line);
        dm_close(&c);
        return 1;
    }
    int n = sp->slow ? cfg->samples_slow : cfg->samples_fast;
    if (n > MAXS) n = MAXS;
    char out[DM_TEXT_MAX];

    /* warm-up (caches of constants, first allocations) */
    for (int i = 0; i < 8; i++) {
        int k = i % na;
        if (sp->op == -1) dm_parse(&c, 15, text[k]);
        else if (sp->op == -2) dm_format(&c, k, out, sizeof out);
        else dm_op2(&c, (dm_op)sp->op, 15, k, 8 + k % nb);
    }
    /* counter overhead */
    for (int i = 0; i < 64; i++) {
        uint64_t t0 = bench_ticks();
        uint64_t t1 = bench_ticks();
        samples[i] = (uint32_t)(t1 - t0);
    }
    qsort(samples, 64, sizeof samples[0], cmp_u32);
    uint32_t over = samples[32];

    f = 0;
    for (int i = 0; i < n; i++) {
        int k = i % na, kb = 8 + i % nb;
        uint64_t t0 = bench_ticks();
        if (sp->op == -1) f |= dm_parse(&c, 15, text[k]);
        else if (sp->op == -2) dm_format(&c, k, out, sizeof out);
        else f |= dm_op2(&c, (dm_op)sp->op, 15, k, kb);
        uint64_t t1 = bench_ticks();
        uint64_t d = t1 - t0;
        samples[i] = (uint32_t)(d > over ? d - over : 0);
    }
    uint64_t b0 = bench_ticks();
    for (int i = 0; i < n; i++) {
        int k = i % na, kb = 8 + i % nb;
        if (sp->op == -1) dm_parse(&c, 15, text[k]);
        else if (sp->op == -2) dm_format(&c, k, out, sizeof out);
        else dm_op2(&c, (dm_op)sp->op, 15, k, kb);
    }
    uint64_t b1 = bench_ticks();
    dm_close(&c);

    double sum = 0, sq = 0;
    for (int i = 0; i < n; i++) sum += samples[i];
    double mean = sum / n;
    for (int i = 0; i < n; i++) sq += (samples[i] - mean) * (samples[i] - mean);
    qsort(samples, (size_t)n, sizeof samples[0], cmp_u32);
    double tpu = bench_ticks_per_us();
    double sd = n > 1 ? __builtin_sqrt(sq / (n - 1)) : 0;
    double ops = (double)n / ticks_us(b1 - b0) * 1e6;
    snprintf(line, sizeof line, "%s,%d,%s,%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.0f,%x", pf->backend,
             pf->prec, sp->name, dataset, n, samples[0] / tpu, samples[n / 2] / tpu, mean / tpu,
             samples[(int)(n * 0.95)] / tpu, samples[(int)(n * 0.99)] / tpu, samples[n - 1] / tpu, sd / tpu,
             ops, f | pf_in);
    bench_emit(line);
    return 1;
}

int bench_run(const bench_cfg *cfg)
{
    static const char *const sets[] = {"typical", "full", "extreme"};
    char line[160];
    int cases = 0;
    uint64_t t0 = bench_ticks(), t1 = bench_ticks();
    snprintf(line, sizeof line, "# ticks_per_us=%.3f counter_read_ticks=%u", bench_ticks_per_us(),
             (unsigned)(t1 - t0));
    bench_emit(line);
    bench_emit("backend,prec,op,dataset,n,min_us,median_us,mean_us,p95_us,p99_us,max_us,sd_us,ops_per_s,flags");
    for (size_t p = 0; p < sizeof profiles / sizeof profiles[0]; p++) {
        if (cfg->only_backend && strcmp(cfg->only_backend, profiles[p].backend)) continue;
        for (size_t s = 0; s < sizeof specs / sizeof specs[0]; s++) {
            if (cfg->only_op && strcmp(cfg->only_op, specs[s].name)) continue;
            for (int d = 0; d < 3; d++) {
                cases += run_case(&profiles[p], &specs[s], sets[d], cfg);
                bench_yield();
            }
        }
    }
    return cases;
}
