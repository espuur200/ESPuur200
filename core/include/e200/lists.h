/* The lists of HP Calc's Cash Flows and List Stat: rows of one or two
 * numbers (a flow and its count; X and Y), either of which may be blank
 * while it is being typed in.
 *
 * Each is a plain text file on the card that Notes can edit too, a row a
 * line: "X", "X Y", or "- Y" for a blank X. Blank lines and lines from
 * '#' are skipped. */
#ifndef E200_LISTS_H
#define E200_LISTS_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/dec.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Rows kept at most. */
#define E200_LIST_MAX 9999

typedef struct {
    e200_dec v[2];
    uint8_t has; /* bit 0: v[0] is there, bit 1: v[1] */
} e200_list_row;

typedef struct {
    e200_list_row *rows;
    int n, cap;
    long long file_mtime, file_size;
} e200_list;

void e200_list_init(e200_list *l);
void e200_list_free(e200_list *l);

/* Read `path`; a missing file is an empty list. False, with the list as
 * it was, when it cannot be read. */
bool e200_list_load(e200_list *l, const char *path);
/* Read it again if it changed since it was read or written. */
bool e200_list_reload(e200_list *l, const char *path);
/* Write it, making its folder if need be. */
bool e200_list_save(e200_list *l, const char *path);

/* Row i's column `col` set (i == n adds a row). False at the limit or when
 * memory runs out. */
bool e200_list_set(e200_list *l, int i, int col, e200_dec v);
/* A blank row before row i. */
bool e200_list_insert(e200_list *l, int i);
void e200_list_delete(e200_list *l, int i);
void e200_list_clear(e200_list *l);
/* X and Y swapped in every row. */
void e200_list_swap(e200_list *l);
/* The rows in order of column `col`, least first, blanks last; the pairs
 * kept together. */
void e200_list_sort(e200_list *l, int col);

/* Column `col` of the rows that have it (with `both`, of the rows that
 * have both), into `out` (room for n); gives how many. */
int e200_list_column(const e200_list *l, int col, bool both, e200_dec *out);

#ifdef __cplusplus
}
#endif

#endif
