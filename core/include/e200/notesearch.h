/* Searching the vault: the notes that hold a text, and the notes that link
 * to a note (backlinks). A search reads a few notes at a time, so that the
 * caller stays responsive and can stop it, and gathers its results as rows
 * to show: a row for each note found, then a row for each of its lines
 * that matched. The editor's list of headings uses the same rows.
 *
 * This module allocates memory and reads files with stdio. */
#ifndef E200_NOTESEARCH_H
#define E200_NOTESEARCH_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/vault.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Most rows kept: a search stops when it has this many. */
#define E200_NS_MAX_ROWS 1000
/* Longest text a row keeps, in bytes. */
#define E200_NS_ROW_TEXT 120
/* Longest text searched for. */
#define E200_NS_PAT_MAX 128
/* Notes larger than this are passed over, as the editor would not open them. */
#define E200_NS_FILE_MAX (4u << 20)
/* A row's note when it is the note open, not one of the index. */
#define E200_NS_HERE (-1L)

typedef enum { E200_NS_TEXT, E200_NS_LINKS } e200_ns_kind;

typedef struct {
    long note;          /* position in the index, or E200_NS_HERE */
    unsigned long line; /* logical line, from 1; 0 for the row naming a note */
    size_t col, len;    /* where the match is in that line, in bytes */
    int level;          /* a heading's level, in a list of headings */
    char *text;         /* what the row shows */
    size_t mark;        /* where the match starts in the text (len bytes of it, if
                           they fit) */
} e200_ns_row;

/* Kept small, as the editor holds two of these in internal RAM on the
 * board: the strings are the caller's or on the heap. */
typedef struct {
    e200_ns_kind kind;
    const char *root; /* the caller's, which must outlive the search */
    char *pat;        /* the text searched for */
    size_t pat_len;
    bool case_sensitive;
    char *target;     /* backlinks: the note linked to, from the root */
    long target_note;           /* its position in the index, or -1 */
    long given;                 /* a note searched from text the caller gave, or -1 */

    e200_vault_index index;
    size_t next; /* the next note to read */
    e200_ns_row *rows;
    size_t count, cap;
    size_t notes; /* notes with something found */
    size_t hits;  /* lines found */
    bool done;      /* every note has been read, or the search stopped */
    bool truncated; /* stopped at E200_NS_MAX_ROWS, or the index was cut short */
    bool failed;    /* memory ran out */
} e200_ns;

/* An empty list, done, for rows the caller adds itself. */
void e200_ns_init(e200_ns *s);

/* Start a search for the text in every note under root (a string that
 * must outlive the search), ASCII letter case aside unless case_sensitive. Returns false if the vault cannot be read or
 * memory runs out. Call e200_ns_step until done. */
bool e200_ns_start_text(e200_ns *s, const char *root, const char *pat, bool case_sensitive);

/* Start a search for the links to `target` (a note's path from root): a
 * [[wiki link]] that resolves to it as the editor resolves one, or an
 * inline link whose path leads to it. Links in the note itself are left
 * out. */
bool e200_ns_start_links(e200_ns *s, const char *root, const char *target);

/* Search text[0..len) for the note at `path` (from the root) in place of
 * its file, for a note open with unsaved changes. Call before the first
 * step. */
void e200_ns_give(e200_ns *s, const char *path, const char *text, size_t len);

/* Read notes until about `budget` bytes have been read (one note at
 * least). Returns true if rows were added or the search is now done. */
bool e200_ns_step(e200_ns *s, size_t budget);

/* Stop: done, with the rows found so far. */
void e200_ns_stop(e200_ns *s);

/* Add a row. The text is copied, cut to E200_NS_ROW_TEXT bytes at a
 * character boundary. Returns false if memory ran out or the list is
 * full. */
bool e200_ns_add(e200_ns *s, long note, unsigned long line, size_t col, size_t len, int level,
                 const char *text, size_t n);

/* The note of a row as a path from the root ("" for E200_NS_HERE). */
const char *e200_ns_path(const e200_ns *s, const e200_ns_row *row);

void e200_ns_free(e200_ns *s);

/* ---- Parts exposed for the tests ---------------------------------------- */

/* Search one note's text, as a step does for each file. */
bool e200_ns_scan(e200_ns *s, long note, const char *text, size_t len);

#ifdef __cplusplus
}
#endif

#endif
