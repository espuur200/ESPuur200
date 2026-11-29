/* Benchmark of the abstraction layer's backends, shared by the host and the
 * ESP32-S3 (benchmarks/bench_host.c, platforms/esp32s3). */
#ifndef DM_BENCH_H
#define DM_BENCH_H

#include <stdint.h>

#include "dm.h"

/* Platform hooks. */
uint64_t bench_ticks(void);            /* a monotonic counter */
double bench_ticks_per_us(void);       /* its rate */
void bench_emit(const char *line);     /* one result line, outside any timed loop */
void bench_yield(void);                /* between cases (watchdog on the board) */

typedef struct {
    const char *only_backend; /* NULL for all */
    const char *only_op;      /* NULL for all */
    int samples_fast;         /* timed calls a case for cheap operations */
    int samples_slow;         /* for transcendental ones */
} bench_cfg;

/* Runs every case and emits CSV lines (a header first). Returns the number
 * of cases run. */
int bench_run(const bench_cfg *cfg);

#endif
