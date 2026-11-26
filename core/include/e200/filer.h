/* Filer's windows: the list of one directory, after the HP 200LX Filer's
 * File List (User's Guide, chapter 22; the Connectivity Pack's Filer).
 *
 * A window shows one directory of a file system (fs.h) below a root it
 * never leaves: the card on the device. Its path is kept relative to the
 * root ("" for the root itself) and shown with a leading '/'. The list
 * starts with ".." (Filer's "View Up") below the root, then directories,
 * then files, each group in the sort order; the filter ("*.md") picks
 * files only. Entries can be tagged for Copy, Move and Delete.
 *
 * Names starting with '.' are hidden unless asked for; so are the
 * leftovers of an interrupted save (safefile.h), which a listing puts
 * right first, and Filer's own temporary files (".NAME.e200part"), which
 * a listing removes.
 *
 * The list is kept in two blocks (the entries and their names), so that a
 * large directory goes to PSRAM on the device in one allocation. */
#ifndef E200_FILER_H
#define E200_FILER_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/fs.h"
#include "e200/vault.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The suffix of a file being copied, and the most entries listed. */
#define E200_FILER_PART ".e200part"
#define E200_FILER_MAX_ENTRIES 5000
#define E200_FILER_FILTER_MAX 64

typedef enum {
    E200_FILER_BY_NAME,
    E200_FILER_BY_EXT,
    E200_FILER_BY_DATE,
    E200_FILER_BY_SIZE
} e200_filer_sort;

typedef struct {
    e200_filer_sort sort;
    bool descending;
    bool hidden;                         /* show names starting with '.' */
    char filter[E200_FILER_FILTER_MAX]; /* "*" for every file */
} e200_filer_opts;

typedef struct {
    size_t name; /* offset in the names block */
    e200_fs_info info;
    bool up;     /* the ".." entry */
    bool tagged;
} e200_filer_entry;

typedef struct {
    const e200_fs *fs;
    const char *root;           /* not owned */
    char rel[E200_PATH_MAX];    /* the directory, relative to root */
    e200_filer_entry *items;
    size_t count, cap;
    char *names;
    size_t names_len, names_cap;
    bool truncated; /* more than E200_FILER_MAX_ENTRIES */
    size_t sel, top; /* the entry chosen and the first shown */
} e200_filer_pane;

void e200_filer_opts_init(e200_filer_opts *o);

/* A window on `root` (which must outlive it) at its top. Nothing is read
 * until e200_filer_read. */
void e200_filer_pane_init(e200_filer_pane *p, const e200_fs *fs, const char *root);
void e200_filer_pane_free(e200_filer_pane *p);

/* Read the directory again. The entry called `select` is chosen if it is
 * there (NULL: the one chosen before, by name); tags are kept by name.
 * Returns the error; on failure the list is left empty but for "..". */
e200_fs_err e200_filer_read(e200_filer_pane *p, const e200_filer_opts *o, const char *select);

/* Go to the directory `rel` (relative to the root, normalised) and read
 * it, choosing `select`. On failure the window stays where it was. */
e200_fs_err e200_filer_go(e200_filer_pane *p, const e200_filer_opts *o, const char *rel,
                          const char *select);

/* Up one directory, the one left chosen. False at the root. */
bool e200_filer_up(e200_filer_pane *p, const e200_filer_opts *o);

/* The name of entry i, and the full path (root, rel and name) of it or of
 * the directory itself (i < 0). False if it does not fit. */
const char *e200_filer_name(const e200_filer_pane *p, size_t i);
bool e200_filer_path(const e200_filer_pane *p, long i, char *out, size_t cap);

/* The directory as shown: "/" and rel. */
void e200_filer_shown_path(const e200_filer_pane *p, char *out, size_t cap);

/* Turn what was typed for a place ("/notes", "../x", "y") into a path
 * relative to the root, from the directory `from` (relative too).
 * False if it would leave the root or is too long. */
bool e200_filer_resolve(const char *from, const char *typed, char *rel, size_t cap);

/* Tag or untag entry i (".." never), all entries, or none. */
void e200_filer_tag(e200_filer_pane *p, size_t i, bool on);
void e200_filer_tag_all(e200_filer_pane *p, bool on);
size_t e200_filer_tagged(const e200_filer_pane *p);

typedef struct {
    size_t dirs, files;
    unsigned long long bytes; /* of the files */
} e200_filer_counts;

/* Of the whole list, or of the tagged entries. */
void e200_filer_count(const e200_filer_pane *p, bool tagged_only, e200_filer_counts *out);

/* Choose the first entry from `from` on whose name starts with `prefix`
 * (letter case aside, ASCII). False if none does. */
bool e200_filer_seek(e200_filer_pane *p, const char *prefix, size_t from);

/* True if `name` matches one of the patterns in `filter` (separated by
 * ';' or blanks; '*' and '?', ASCII letter case aside). */
bool e200_filer_match(const char *filter, const char *name);

/* "1,234,567" */
void e200_filer_thousands(unsigned long long n, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
