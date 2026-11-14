/* The vault: a folder tree of notes. Path helpers, directory listing, an
 * index of all notes, and link resolution.
 *
 * Paths use '/' as the separator. This module uses the POSIX directory
 * calls (opendir, readdir, stat, mkdir), which ESP-IDF also provides. */
#ifndef E200_VAULT_H
#define E200_VAULT_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E200_PATH_MAX 512
#define E200_VAULT_MAX_NOTES 5000
#define E200_VAULT_MAX_DEPTH 8

/* ---- Paths -------------------------------------------------------------- */

/* out = a + "/" + b. An absolute b replaces a. Returns false if the result
 * does not fit in cap bytes. */
bool e200_path_join(char *out, size_t cap, const char *a, const char *b);

/* Directory part of a path: "a/b.md" gives "a", "b.md" gives ".". */
void e200_path_dir(const char *path, char *out, size_t cap);

/* Remove "." parts, doubled slashes and "x/.." pairs in place. Returns
 * false if the path would climb above its starting point. */
bool e200_path_normalize(char *path);

/* If path lies inside root, the part of it after root; otherwise NULL. */
const char *e200_path_inside(const char *root, const char *path);

/* True for names ending in .md or .markdown, in any letter case. */
bool e200_path_is_note(const char *name);

typedef enum { E200_PATH_MISSING, E200_PATH_FILE, E200_PATH_DIR, E200_PATH_OTHER } e200_path_kind;
e200_path_kind e200_path_stat(const char *path);

/* Create the folder at path, and any folders above it that are missing.
 * Returns true if the folder exists afterwards. */
bool e200_path_make_dirs(const char *path);

/* ---- Directory listing -------------------------------------------------- */

typedef struct {
    char *name;
    bool is_dir;
} e200_dir_entry;

typedef struct {
    e200_dir_entry *items;
    size_t count;
} e200_dir_list;

/* List a directory: folders first, then files, each group sorted by name
 * without regard to ASCII letter case. Names starting with '.' are left
 * out. Returns false if the directory cannot be read or memory runs out;
 * the list is then empty. */
bool e200_dir_read(const char *dir, e200_dir_list *out);
void e200_dir_free(e200_dir_list *list);

/* ---- Note index --------------------------------------------------------- */

typedef struct {
    char **paths; /* note paths relative to the root, sorted */
    size_t count;
    bool truncated; /* the limits on depth or count cut the scan short */
} e200_vault_index;

/* Find every note under root. Folders and files whose names start with '.'
 * are skipped. Returns false if root cannot be read or memory runs out. */
bool e200_vault_scan(const char *root, e200_vault_index *out);
void e200_vault_index_free(e200_vault_index *index);

/* Resolve a wiki-link target to an index entry. The target may include
 * folders and may omit the .md extension. A path match from the root wins;
 * otherwise the note whose file name matches, preferring the shortest path.
 * Letter case is ignored for ASCII. Returns the entry's position or -1. */
long e200_vault_find(const e200_vault_index *index, const char *target, size_t target_len);

/* True if every space-separated word of query occurs in path, ignoring
 * ASCII letter case. An empty query matches everything. */
bool e200_vault_match(const char *path, const char *query);

#ifdef __cplusplus
}
#endif

#endif
