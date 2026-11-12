/* Minimal test helpers. A failed check is reported and counted; the test
 * program exits non-zero if any check failed. */
#ifndef E200_TEST_CHECK_H
#define E200_TEST_CHECK_H

#include <stdio.h>

static int check_failures;
static int check_count;

#define CHECK(cond)                                                              \
    do {                                                                         \
        check_count++;                                                           \
        if (!(cond)) {                                                           \
            check_failures++;                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                        \
    } while (0)

#define CHECK_EQ(a, b)                                                           \
    do {                                                                         \
        long long check_a = (long long)(a), check_b = (long long)(b);            \
        check_count++;                                                           \
        if (check_a != check_b) {                                                \
            check_failures++;                                                    \
            fprintf(stderr, "FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__,   \
                    __LINE__, #a, #b, check_a, check_b);                         \
        }                                                                        \
    } while (0)

static int check_report(const char *name)
{
    printf("%s: %d checks, %d failed\n", name, check_count, check_failures);
    return check_failures ? 1 : 0;
}

#endif
