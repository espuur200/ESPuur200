/* T24: independent contexts in concurrent threads. Each thread opens its
 * own context on one backend and computes the same sequence; every result
 * must equal the single-threaded one. Run under ThreadSanitizer too
 * (-DDM_SANITIZE_THREAD=ON) to see shared state.
 *
 *   thread_test BACKEND PREC ROUNDING [threads] */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dm.h"

#define N 400

static const char *backend;
static int prec;
static dm_round rnd;
static char expect[N][128];

static void work(char out[N][128])
{
    dm_ctx c;
    if (dm_open(&c, dm_find(backend), prec, rnd) != 0) return;
    static const dm_op ops[] = {DM_SQRT, DM_EXP, DM_LN, DM_SIN, DM_ATAN, DM_SIND, DM_POW, DM_DIV};
    for (int i = 0; i < N; i++) {
        char t[64];
        snprintf(t, sizeof t, "%d.%03d", 1 + i % 7, (i * 37) % 1000);
        dm_parse(&c, 0, t);
        dm_parse(&c, 1, "1.5");
        dm_op2(&c, ops[i % 8], 2, 0, 1);
        dm_format(&c, 2, out[i], 128);
    }
    dm_close(&c);
}

static void *thread(void *arg)
{
    static char (*mine)[128];
    char(*out)[128] = malloc(sizeof(char[N][128]));
    (void)mine;
    for (int rep = 0; rep < 20; rep++) {
        work(out);
        for (int i = 0; i < N; i++)
            if (strcmp(out[i], expect[i])) {
                (*(int *)arg)++;
                break;
            }
    }
    free(out);
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc < 4) return 2;
    backend = argv[1];
    prec = atoi(argv[2]);
    rnd = (dm_round)dm_round_from_name(argv[3]);
    int nt = argc > 4 ? atoi(argv[4]) : 4;
    work(expect);
    pthread_t th[16];
    int bad[16] = {0};
    for (int i = 0; i < nt; i++) pthread_create(&th[i], NULL, thread, &bad[i]);
    int total = 0;
    for (int i = 0; i < nt; i++) {
        pthread_join(th[i], NULL);
        total += bad[i];
    }
    printf("%s/%d: %d threads x 20 runs, %d runs differed from the single-threaded results\n", backend, prec, nt,
           total);
    return total ? 1 : 0;
}
