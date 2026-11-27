/* Copy, Move and Delete for Filer, as jobs done a slice at a time, so
 * that the screen never waits for them (step 19).
 *
 * A job first walks the sources, a directory per slice, and makes a plan:
 * directories to make, files to copy, files and directories to remove.
 * Then it carries the plan out, a block of a file at a time. Esc in Filer
 * cancels it between two slices.
 *
 * - A file is copied to a temporary name in the target directory
 *   (".NAME.e200part") and put in place of the target only when it is
 *   complete (e200_fs.replace), so a cancel, an error or a power cut
 *   leaves the old file or none, never part of one. A leftover temporary
 *   file is removed when Filer next lists its directory (filer.h). The
 *   modification time is copied.
 * - An existing file at the target is asked about (Yes, No, All,
 *   Cancel); a directory at the target is merged into.
 * - Move renames when it can (the same file system, nothing at the
 *   target), and otherwise copies each file and removes the source once
 *   its copy is in place; a source directory is removed at the end if it
 *   is empty then.
 * - Delete removes everything in a directory, then the directory.
 * - Before writing, the bytes to copy are compared with the room left on
 *   the target, when the file system knows it.
 * - Either side may be the server (remote.h), whose calls answer AGAIN
 *   until their answer comes: the job then waits for the next slice and
 *   makes the same call again, so every part of it keeps how far it got.
 *   Links (on the server) are never gone through: Copy leaves them,
 *   Delete removes the link itself; a link chosen as a source is refused.
 * - The target must be a directory that is there, unless asked to make it
 *   (Backup).
 *
 * The plan is kept in two growing blocks (the steps and their paths), so
 * that a large tree goes to PSRAM on the device. */
#ifndef E200_FSJOB_H
#define E200_FSJOB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/fs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Most steps in one job, and the block a file is copied in. */
#define E200_FSJOB_MAX_STEPS 50000
#define E200_FSJOB_BLOCK (32 * 1024)

typedef enum { E200_FSJOB_COPY, E200_FSJOB_MOVE, E200_FSJOB_DELETE } e200_fsjob_kind;

typedef enum {
    E200_FSJOB_SCANNING,
    E200_FSJOB_RUNNING,
    E200_FSJOB_ASK_REPLACE, /* e200_fsjob_answer */
    E200_FSJOB_DONE,
    E200_FSJOB_FAILED,      /* e200_fsjob_error */
    E200_FSJOB_CANCELLED
} e200_fsjob_state;

typedef enum {
    E200_FSJOB_YES,
    E200_FSJOB_NO,
    E200_FSJOB_ALL,
    E200_FSJOB_CANCEL
} e200_fsjob_reply;

typedef struct {
    size_t files_done, files_total;
    size_t dirs_done; /* directories removed (Delete) */
    unsigned long long bytes_done, bytes_total;
    const char *name; /* the file or directory being worked on, or "" */
} e200_fsjob_progress;

typedef struct e200_fsjob e200_fsjob;

/* Start a job on `count` sources (full paths on `src`). For Copy and
 * Move, `target` is the directory they go into on `dst`; or, when
 * `as_name` is true and there is one source, the full path it is to
 * have. Delete takes neither. Returns NULL when memory runs out. */
e200_fsjob *e200_fsjob_new(e200_fsjob_kind kind, const e200_fs *src, const e200_fs *dst,
                           const char *const *sources, size_t count, const char *target,
                           bool as_name);
void e200_fsjob_free(e200_fsjob *j);

/* Before the first step, for Backup: `unchanged` leaves a file alone when
 * the target has the same size and is not older (2 s either way, for
 * FAT's clock), and `overwrite` replaces files at the target without
 * asking. */
void e200_fsjob_options(e200_fsjob *j, bool unchanged, bool overwrite);

/* Backup: make the target directory (and those above it) when it is not
 * there; otherwise a missing target fails the job. */
void e200_fsjob_make_target(e200_fsjob *j);

/* True when the last step stopped on a call that has not been answered
 * yet (a back end on the network, fs.h): step again on the next tick
 * rather than at once. */
bool e200_fsjob_waiting(const e200_fsjob *j);

/* How many files were left alone as unchanged. */
size_t e200_fsjob_unchanged(const e200_fsjob *j);

/* Do up to about `budget` bytes of work (a directory listed or a file
 * made or removed counts 4 KB). Returns the state after it. */
e200_fsjob_state e200_fsjob_step(e200_fsjob *j, size_t budget);

e200_fsjob_state e200_fsjob_state_of(const e200_fsjob *j);
void e200_fsjob_progress_of(const e200_fsjob *j, e200_fsjob_progress *out);

/* While ASK_REPLACE: the name of the file that exists, and the answer. */
const char *e200_fsjob_asking(const e200_fsjob *j);
void e200_fsjob_answer(e200_fsjob *j, e200_fsjob_reply a);

/* Stop now, removing a file half copied. */
void e200_fsjob_cancel(e200_fsjob *j);

/* While FAILED: why, and the name it happened to. */
e200_fs_err e200_fsjob_error(const e200_fsjob *j, const char **name, const char **text);

/* How many files were left alone because the answer was No. */
size_t e200_fsjob_skipped(const e200_fsjob *j);

/* Make `path` on `fs` and every directory above it that is missing. */
e200_fs_err e200_fs_make_dirs(const e200_fs *fs, const char *path);

#ifdef __cplusplus
}
#endif

#endif
