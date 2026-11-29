/* The benchmark on the host: CLOCK_MONOTONIC in nanoseconds.
 *
 *   dm_bench [--backend NAME] [--op NAME] [--fast N] [--slow N] > out.csv */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bench.h"

uint64_t bench_ticks(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

double bench_ticks_per_us(void) { return 1000.0; }
void bench_emit(const char *line) { printf("%s\n", line); }
void bench_yield(void) { fflush(stdout); }

int main(int argc, char **argv)
{
    bench_cfg cfg = {NULL, NULL, 4000, 1000};
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--backend")) cfg.only_backend = argv[i + 1];
        else if (!strcmp(argv[i], "--op")) cfg.only_op = argv[i + 1];
        else if (!strcmp(argv[i], "--fast")) cfg.samples_fast = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--slow")) cfg.samples_slow = atoi(argv[i + 1]);
    }
    int n = bench_run(&cfg);
    fprintf(stderr, "%d cases\n", n);
    return 0;
}
