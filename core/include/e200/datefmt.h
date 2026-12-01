/* How dates and times are shown and typed: the date format and the 12 or
 * 24 hour clock chosen in Setup (E200_DATE_FORMAT, E200_TIME_FORMAT), after
 * the 200LX's Setup, which set them for every application.
 *
 * They are for what a person reads and types: the launcher's clock, Filer's
 * file times, Calc's dates (its date numbers follow the order too, as HP
 * Calc's do: dec.h), the lock screen and Setup's clock. Dates written into
 * files for programs to read (conversation logs, captures, file names) stay
 * ISO 8601 whatever is chosen.
 *
 * The choice is kept for the whole program: the run loop sets it once from
 * the settings at start. Until then it is ISO dates and a 24-hour clock. */
#ifndef E200_DATEFMT_H
#define E200_DATEFMT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    E200_DF_ISO = 0,   /* 2026-12-01 */
    E200_DF_YMD_SLASH, /* 2026/12/01 */
    E200_DF_DMY_SLASH, /* 01/12/2026 */
    E200_DF_MDY_SLASH, /* 12/01/2026 */
    E200_DF_DMY_DOT,   /* 01.12.2026 */
    E200_DF_DMY_MON,   /* 01-Dec-2026 */
    E200_DF_COUNT
} e200_date_style;

/* The style's name as the settings file has it ("DD/MM/YYYY"). */
const char *e200_datefmt_name(e200_date_style style);

/* The style a name gives (any case). False for no such style. */
bool e200_datefmt_parse_style(const char *name, e200_date_style *out);

/* Use `style` and a 12-hour clock (h12) or a 24-hour one from now on.
 * Calc's date numbers take the order of the style's day, month and year
 * (e200_dec_set_date_order). */
void e200_datefmt_set(e200_date_style style, bool h12);

e200_date_style e200_datefmt_style(void);
bool e200_datefmt_12h(void);

/* A date in the style: "01/12/2026". */
void e200_datefmt_date(char *out, size_t cap, int year, int month, int day);

/* The same with a two-digit year, for narrow columns ("01/12/26"), and how
 * many cells it always takes in the style now set. */
void e200_datefmt_date_short(char *out, size_t cap, int year, int month, int day);
int e200_datefmt_date_short_cells(void);

/* A time: "14:03", or "2:03 pm" on a 12-hour clock. */
void e200_datefmt_time(char *out, size_t cap, int hour, int minute);

/* The same for narrow columns, always e200_datefmt_time_short_cells()
 * cells: "14:03", or " 2:03p". */
void e200_datefmt_time_short(char *out, size_t cap, int hour, int minute);
int e200_datefmt_time_short_cells(void);

/* A moment in local time as date and time ("01/12/2026 2:03 pm"), or "--"
 * when `unix_s` is 0 or less (the time is not known). */
void e200_datefmt_when(char *out, size_t cap, int64_t unix_s);

/* Read a date typed in the style now set: its numbers in the style's order
 * with anything between them, a month's name or its first three letters
 * where the style has one, and a year of two digits taken as 20YY. A date
 * whose first number has four digits is read as year, month, day whatever
 * the style. False, with nothing set, for anything else or a day not on
 * the calendar (1970 to 2099). */
bool e200_datefmt_parse_date(const char *text, int *year, int *month, int *day);

/* Read a time: hours and minutes (and seconds, ignored) with anything but a
 * digit between them, and on either clock "am" or "pm" (or "a", "p") after
 * them for a 12-hour time. False for anything else. */
bool e200_datefmt_parse_time(const char *text, int *hour, int *minute);

/* How a time is typed on the clock now set: "HH:MM" or "H:MM am/pm". */
const char *e200_datefmt_time_pattern(void);

#ifdef __cplusplus
}
#endif

#endif
