/* Time zones by place (tzones.h). */
#include "e200/tzones.h"

#include <ctype.h>
#include <string.h>

/* Europe's summer time: the last Sunday of March to the last of October,
 * at 01:00 UTC. North America's: the second Sunday of March to the first
 * of November, at 02:00 local. */
const e200_tzone e200_tzones[] = {
    {"UTC", "UTC+0", "UTC0"},
    {"London, Dublin", "UTC+0/+1", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Lisbon", "UTC+0/+1", "WET0WEST,M3.5.0/1,M10.5.0"},
    {"Lagos", "UTC+1", "WAT-1"},
    {"Paris, Berlin, Rome", "UTC+1/+2", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Johannesburg", "UTC+2", "SAST-2"},
    {"Cairo", "UTC+2/+3", "EET-2EEST,M4.5.5/0,M10.5.4/24"},
    {"Athens, Helsinki, Kyiv", "UTC+2/+3", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Istanbul", "UTC+3", "TRT-3"},
    {"Moscow", "UTC+3", "MSK-3"},
    {"Nairobi", "UTC+3", "EAT-3"},
    {"Riyadh", "UTC+3", "AST-3"},
    {"Tehran", "UTC+3:30", "IRST-3:30"},
    {"Dubai", "UTC+4", "GST-4"},
    {"Karachi", "UTC+5", "PKT-5"},
    {"India", "UTC+5:30", "IST-5:30"},
    {"Kathmandu", "UTC+5:45", "NPT-5:45"},
    {"Dhaka", "UTC+6", "BST-6"},
    {"Bangkok, Jakarta, Hanoi", "UTC+7", "ICT-7"},
    {"Singapore, Kuala Lumpur", "UTC+8", "SGT-8"},
    {"Beijing, Shanghai, Taipei", "UTC+8", "CST-8"},
    {"Hong Kong", "UTC+8", "HKT-8"},
    {"Manila", "UTC+8", "PHT-8"},
    {"Perth", "UTC+8", "AWST-8"},
    {"Seoul", "UTC+9", "KST-9"},
    {"Tokyo", "UTC+9", "JST-9"},
    {"Adelaide", "UTC+9:30/+10:30", "ACST-9:30ACDT,M10.1.0,M4.1.0/3"},
    {"Darwin", "UTC+9:30", "ACST-9:30"},
    {"Brisbane", "UTC+10", "AEST-10"},
    {"Sydney, Melbourne", "UTC+10/+11", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Auckland", "UTC+12/+13", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"Honolulu", "UTC-10", "HST10"},
    {"Anchorage", "UTC-9/-8", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"Los Angeles, Vancouver", "UTC-8/-7", "PST8PDT,M3.2.0,M11.1.0"},
    {"Phoenix", "UTC-7", "MST7"},
    {"Denver", "UTC-7/-6", "MST7MDT,M3.2.0,M11.1.0"},
    {"Mexico City", "UTC-6", "CST6"},
    {"Chicago", "UTC-6/-5", "CST6CDT,M3.2.0,M11.1.0"},
    {"New York, Toronto", "UTC-5/-4", "EST5EDT,M3.2.0,M11.1.0"},
    {"Halifax", "UTC-4/-3", "AST4ADT,M3.2.0,M11.1.0"},
    {"Sao Paulo", "UTC-3", "BRT3"},
    {"Buenos Aires", "UTC-3", "ART3"},
};
const int e200_tzone_count = (int)(sizeof e200_tzones / sizeof e200_tzones[0]);

int e200_tzone_find(const char *rule)
{
    for (int i = 0; i < e200_tzone_count; i++)
        if (strcmp(e200_tzones[i].rule, rule) == 0) return i;
    return -1;
}

/* ---- Checking a rule ------------------------------------------------------- */

static bool name(const char **p)
{
    const char *s = *p;
    if (*s == '<') {
        s++;
        int n = 0;
        while (*s && *s != '>') {
            if (!isalnum((unsigned char)*s) && *s != '+' && *s != '-') return false;
            s++, n++;
        }
        if (*s != '>' || n < 3) return false;
        *p = s + 1;
        return true;
    }
    int n = 0;
    while (isalpha((unsigned char)*s)) s++, n++;
    if (n < 3) return false;
    *p = s;
    return true;
}

/* Digits, at most `max` of them, no more than `hi`. */
static bool number(const char **p, int max, long hi)
{
    const char *s = *p;
    long v = 0;
    int n = 0;
    while (isdigit((unsigned char)*s)) {
        v = v * 10 + (*s++ - '0');
        if (++n > max) return false;
    }
    if (n == 0 || v > hi) return false;
    *p = s;
    return true;
}

/* [+-]hh[:mm[:ss]], hours up to `hours`. */
static bool clock_time(const char **p, int hours)
{
    if (**p == '+' || **p == '-') (*p)++;
    if (!number(p, 3, hours)) return false;
    for (int k = 0; k < 2 && **p == ':'; k++) {
        (*p)++;
        if (!number(p, 2, 59)) return false;
    }
    return true;
}

/* Mm.w.d, Jn or n, then an optional /time. */
static bool date_rule(const char **p)
{
    if (**p == 'M') {
        (*p)++;
        if (!number(p, 2, 12) || **p != '.') return false;
        (*p)++;
        if (!number(p, 1, 5) || **p != '.') return false;
        (*p)++;
        if (!number(p, 1, 6)) return false;
    } else if (**p == 'J') {
        (*p)++;
        if (!number(p, 3, 365)) return false;
    } else if (!number(p, 3, 365)) {
        return false;
    }
    if (**p == '/') {
        (*p)++;
        if (!clock_time(p, 167)) return false;
    }
    return true;
}

bool e200_tz_valid(const char *rule)
{
    const char *p = rule;
    if (!name(&p) || !clock_time(&p, 24)) return false;
    if (!*p) return true;
    if (!name(&p)) return false;
    if (*p && *p != ',' && !clock_time(&p, 24)) return false;
    if (!*p) return true;
    if (*p++ != ',' || !date_rule(&p) || *p++ != ',' || !date_rule(&p)) return false;
    return *p == '\0';
}
