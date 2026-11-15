/* Replacing a file so that an interruption leaves either the previous or
 * the new complete version.
 *
 * A save writes PATH.e200new, flushes and syncs it, and renames it over
 * PATH. POSIX rename replaces the target in one step. FAT (ESP-IDF's
 * vfs_fat, FatFs f_rename) refuses to rename onto an existing file, so
 * there the target is first moved aside to PATH.e200old, the new file is
 * renamed into place, and the old one is removed. The old file exists
 * only while the new one is complete, which is what recovery relies on:
 *
 *   PATH present                 PATH is complete; remove the leftovers.
 *   PATH missing, .e200new and   the replacement was interrupted after the
 *     .e200old present           new file was complete: move it into place.
 *   PATH missing, only .e200old  move the old file back.
 *   PATH missing, only .e200new  a first save was interrupted; the new file
 *                                may be short. It is moved into place, so
 *                                that whatever reached storage is visible.
 *
 * Recovery runs before a file is opened (e200_buf_load) and for every
 * leftover found when a folder is listed (e200_dir_read). Leftover names
 * are never listed. */
#ifndef E200_SAFEFILE_H
#define E200_SAFEFILE_H

#include <stdbool.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E200_SAFE_NEW ".e200new"
#define E200_SAFE_OLD ".e200old"

/* Open the replacement for `path` for writing (binary). Returns NULL if it
 * cannot be created or the name would be too long. */
FILE *e200_safe_begin(const char *path);

/* Finish what e200_safe_begin started: flush, sync and close `f`, then put
 * it in place of `path`. If `ok` is false (the caller's writes failed) or
 * any step fails, the replacement is removed and false is returned; `path`
 * then still holds its previous contents, or is recovered to them by
 * e200_safe_recover. */
bool e200_safe_finish(FILE *f, const char *path, bool ok);

/* Bring `path` back to one complete file after an interrupted save (see
 * above). Harmless when there is nothing to do. Returns false only when
 * `path` is missing and a leftover could not be moved into its place (a
 * storage error): the note exists but cannot be read now, which a caller
 * must not mistake for a note that does not exist. */
bool e200_safe_recover(const char *path);

/* If `name` ends in one of the leftover suffixes, the length without it;
 * otherwise 0. */
size_t e200_safe_leftover(const char *name);

/* Test hook: the rename the module uses, so that a test can make it refuse
 * to replace an existing file as FAT does. Defaults to rename. */
extern int (*e200_safe_rename)(const char *from, const char *to);

#ifdef __cplusplus
}
#endif

#endif
