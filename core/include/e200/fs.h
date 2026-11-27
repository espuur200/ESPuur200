/* A file system as Filer sees it: a table of functions over one tree of
 * files, so that the same list and the same copy, move and delete work on
 * the card and, later, on a server over SFTP (step 19).
 *
 * Paths are the back end's own, with '/' as the separator. A call on the
 * card blocks until it is done; Filer runs them in slices from its tick
 * (fsjob.h). A back end on the network (the server, remote.h) never
 * waits: a call whose answer has not come yet returns E200_FS_AGAIN, and
 * the caller calls again later with the same arguments to take the
 * answer. A call returning AGAIN calls no callback (list), and one that
 * is not called again is still carried out, its answer dropped; closing
 * a file is finished by the back end even if close is not called again.
 * The card never returns AGAIN. */
#ifndef E200_FS_H
#define E200_FS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    E200_FS_OK = 0,
    E200_FS_MISSING, /* no such file or directory */
    E200_FS_EXISTS,  /* something has that name already */
    E200_FS_NOT_EMPTY,
    E200_FS_FULL,    /* no room left */
    E200_FS_DENIED,  /* not allowed (read-only, in use) */
    E200_FS_BAD_NAME,
    E200_FS_NO_MEMORY,
    E200_FS_IO,      /* anything else */
    E200_FS_LOST,    /* the connection to the server broke or timed out */
    E200_FS_AGAIN    /* not done yet: call again, with the same arguments */
} e200_fs_err;

/* LINK only from a back end that does not follow links when listing (the
 * server over SFTP). */
typedef enum { E200_FS_NONE, E200_FS_FILE, E200_FS_DIR, E200_FS_OTHER, E200_FS_LINK } e200_fs_kind;

typedef struct {
    e200_fs_kind kind;
    uint64_t size;
    int64_t mtime; /* seconds since 1970 */
    bool link;     /* a link, the rest being of what it points to (SFTP listing) */
} e200_fs_info;

/* Called for each entry of a directory but "." and ".."; return false to
 * stop. */
typedef bool (*e200_fs_entry_fn)(void *arg, const char *name, const e200_fs_info *info);

typedef struct e200_fs {
    const char *label; /* in a window's title: "Local" */
    void *ctx;
    e200_fs_err (*stat)(void *ctx, const char *path, e200_fs_info *out);
    e200_fs_err (*list)(void *ctx, const char *dir, e200_fs_entry_fn fn, void *arg);
    e200_fs_err (*mkdir)(void *ctx, const char *path);
    e200_fs_err (*rmdir)(void *ctx, const char *path);
    e200_fs_err (*remove)(void *ctx, const char *path);
    /* Rename; fails with EXISTS if `to` is there. */
    e200_fs_err (*rename)(void *ctx, const char *from, const char *to);
    /* Put the complete file `tmp` in place of `path`, which may exist: an
     * interruption leaves the old file or the new one. */
    e200_fs_err (*replace)(void *ctx, const char *tmp, const char *path);
    /* Open for reading, or for writing a new file (an existing one is
     * emptied). NULL on failure, with *err set. */
    void *(*open)(void *ctx, const char *path, bool write, e200_fs_err *err);
    /* Bytes read (0 at the end), or minus an e200_fs_err (-E200_FS_AGAIN:
     * call again). */
    long (*read)(void *ctx, void *file, void *buf, size_t n);
    e200_fs_err (*write)(void *ctx, void *file, const void *buf, size_t n);
    /* Close; for a file written, everything is on the medium when this
     * returns OK. */
    e200_fs_err (*close)(void *ctx, void *file);
    e200_fs_err (*set_mtime)(void *ctx, const char *path, int64_t mtime);
    /* Room left for files under `path`; false when not known. */
    bool (*free_space)(void *ctx, const char *path, uint64_t *out);
} e200_fs;

/* The local file system through the C library and POSIX calls (the card
 * on the device). */
extern const e200_fs e200_fs_local;

/* How the local file system learns the room left: set by the main loop to
 * the hardware layer's e200_hal_storage_free, NULL (not known) otherwise,
 * so that the core needs no hardware layer for it. */
extern bool (*e200_fs_local_free)(const char *path, uint64_t *out);

/* A short message for an error: "Card full". */
const char *e200_fs_err_text(e200_fs_err err);

#ifdef __cplusplus
}
#endif

#endif
