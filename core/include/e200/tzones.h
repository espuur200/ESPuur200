/* Time zones by place, for Setup's list: each a POSIX TZ rule (what
 * E200_TZ holds and the C library's tzset reads, daylight saving time
 * included), with the offsets it gives for the list.
 *
 * The rules are today's (tzdata's POSIX footers, 2026): they hold for the
 * present and the future the governments have announced, not for past
 * changes. Every name is plain letters, as newlib on the device reads
 * them. Any other zone can still be typed as a rule. */
#ifndef E200_TZONES_H
#define E200_TZONES_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *place;  /* "Tokyo" */
    const char *offset; /* "UTC+9", "UTC+0/+1" with daylight saving time */
    const char *rule;   /* "JST-9" */
} e200_tzone;

/* The zones, east of UTC first then west, and how many. */
extern const e200_tzone e200_tzones[];
extern const int e200_tzone_count;

/* The zone whose rule is `rule`, or -1. */
int e200_tzone_find(const char *rule);

/* True if `rule` is a POSIX TZ rule: a name of three letters or more (or
 * one in <...>), an offset of hours (and :minutes), and optionally a
 * daylight name, its offset and when it starts and ends (Mm.w.d, Jn or n,
 * each with an optional /time). */
bool e200_tz_valid(const char *rule);

#ifdef __cplusplus
}
#endif

#endif
