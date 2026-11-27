#define _POSIX_C_SOURCE 200809L
/* The local file system (fs.h) on the C library and POSIX calls, which
 * ESP-IDF's FAT also provides. */
#include "e200/fs.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "e200/safefile.h"
#include "e200/vault.h"

bool (*e200_fs_local_free)(const char *path, uint64_t *out) = NULL;

const char *e200_fs_err_text(e200_fs_err err)
{
    switch (err) {
    case E200_FS_OK: return "Done";
    case E200_FS_MISSING: return "Not found";
    case E200_FS_EXISTS: return "Name already used";
    case E200_FS_NOT_EMPTY: return "Directory not empty";
    case E200_FS_FULL: return "Not enough room";
    case E200_FS_DENIED: return "Not allowed";
    case E200_FS_BAD_NAME: return "Bad name";
    case E200_FS_NO_MEMORY: return "Out of memory";
    case E200_FS_LOST: return "Connection lost";
    case E200_FS_AGAIN: return "Busy";
    default: return "Cannot read or write";
    }
}

static e200_fs_err from_errno(int e)
{
    switch (e) {
    case ENOENT:
    case ENOTDIR: return E200_FS_MISSING;
    case EEXIST: return E200_FS_EXISTS;
#if defined(ENOTEMPTY)
    case ENOTEMPTY: return E200_FS_NOT_EMPTY;
#endif
    case ENOSPC: return E200_FS_FULL;
    case EACCES:
    case EPERM:
    case EROFS:
    case EBUSY: return E200_FS_DENIED;
    case ENAMETOOLONG:
    case EINVAL: return E200_FS_BAD_NAME;
    case ENOMEM: return E200_FS_NO_MEMORY;
    default: return E200_FS_IO;
    }
}

static e200_fs_err l_stat(void *ctx, const char *path, e200_fs_info *out)
{
    (void)ctx;
    struct stat st;
    memset(out, 0, sizeof *out);
    if (stat(path, &st) != 0) return from_errno(errno);
    out->kind = S_ISDIR(st.st_mode) ? E200_FS_DIR : S_ISREG(st.st_mode) ? E200_FS_FILE
                                                                        : E200_FS_OTHER;
    out->size = st.st_size > 0 ? (uint64_t)st.st_size : 0;
    out->mtime = (int64_t)st.st_mtime;
    return E200_FS_OK;
}

static e200_fs_err l_list(void *ctx, const char *dir, e200_fs_entry_fn fn, void *arg)
{
    DIR *d = opendir(dir);
    if (!d) return from_errno(errno);
    struct dirent *de;
    e200_fs_err err = E200_FS_OK;
    while ((de = readdir(d)) != NULL) {
        const char *n = de->d_name;
        if (n[0] == '.' && (n[1] == '\0' || (n[1] == '.' && n[2] == '\0'))) continue;
        char full[E200_PATH_MAX];
        if (!e200_path_join(full, sizeof full, dir, n)) continue;
        e200_fs_info info;
        if (l_stat(ctx, full, &info) != E200_FS_OK) continue;
        if (!fn(arg, n, &info)) break;
    }
    closedir(d);
    return err;
}

static e200_fs_err l_mkdir(void *ctx, const char *path)
{
    (void)ctx;
    return mkdir(path, 0777) == 0 ? E200_FS_OK : from_errno(errno);
}

static e200_fs_err l_rmdir(void *ctx, const char *path)
{
    (void)ctx;
    if (rmdir(path) == 0) return E200_FS_OK;
    /* FAT says EACCES or EEXIST for a directory that is not empty. */
    int e = errno;
    return e == EEXIST ? E200_FS_NOT_EMPTY : from_errno(e);
}

static e200_fs_err l_remove(void *ctx, const char *path)
{
    (void)ctx;
    return unlink(path) == 0 ? E200_FS_OK : from_errno(errno);
}

static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static e200_fs_err l_rename(void *ctx, const char *from, const char *to)
{
    (void)ctx;
    /* POSIX rename would replace a file silently; this one must not. A
     * name that differs only in letter case is the same file on FAT,
     * which a rename to itself handles. */
    if (exists(to) && strcmp(from, to) != 0) {
        struct stat a, b;
        if (!(stat(from, &a) == 0 && stat(to, &b) == 0 && a.st_ino == b.st_ino &&
              a.st_dev == b.st_dev && a.st_ino != 0))
            return E200_FS_EXISTS;
    }
    return e200_safe_rename(from, to) == 0 ? E200_FS_OK : from_errno(errno);
}

/* As safefile.c does it, so that FAT (which will not rename onto a file)
 * and a power cut leave the old file or the new one, and a listing
 * (e200_dir_read) puts a leftover .e200old back. */
static e200_fs_err l_replace(void *ctx, const char *tmp, const char *path)
{
    (void)ctx;
    if (!exists(path)) return e200_safe_rename(tmp, path) == 0 ? E200_FS_OK : from_errno(errno);
    if (e200_safe_rename(tmp, path) == 0) return E200_FS_OK; /* POSIX */
    char old[E200_PATH_MAX];
    size_t n = strlen(path);
    if (n + sizeof E200_SAFE_OLD > sizeof old) return E200_FS_BAD_NAME;
    memcpy(old, path, n);
    memcpy(old + n, E200_SAFE_OLD, sizeof E200_SAFE_OLD);
    remove(old); /* a leftover from an earlier failure */
    if (e200_safe_rename(path, old) != 0) return from_errno(errno);
    if (e200_safe_rename(tmp, path) != 0) {
        int e = errno;
        e200_safe_rename(old, path);
        return from_errno(e);
    }
    remove(old);
    return E200_FS_OK;
}

static void *l_open(void *ctx, const char *path, bool write, e200_fs_err *err)
{
    (void)ctx;
    FILE *f = fopen(path, write ? "wb" : "rb");
    *err = f ? E200_FS_OK : from_errno(errno);
    return f;
}

static long l_read(void *ctx, void *file, void *buf, size_t n)
{
    (void)ctx;
    size_t got = fread(buf, 1, n, file);
    if (got == 0 && ferror((FILE *)file)) return -(long)E200_FS_IO;
    return (long)got;
}

static e200_fs_err l_write(void *ctx, void *file, const void *buf, size_t n)
{
    (void)ctx;
    errno = 0;
    if (fwrite(buf, 1, n, file) == n) return E200_FS_OK;
    return errno ? from_errno(errno) : E200_FS_IO;
}

static e200_fs_err l_close(void *ctx, void *file)
{
    (void)ctx;
    FILE *f = file;
    e200_fs_err err = E200_FS_OK;
    errno = 0;
    if (fflush(f) != 0) err = errno ? from_errno(errno) : E200_FS_IO;
    if (err == E200_FS_OK && fsync(fileno(f)) != 0 && errno != EINVAL && errno != EBADF)
        err = from_errno(errno);
    if (fclose(f) != 0 && err == E200_FS_OK) err = from_errno(errno);
    return err;
}

static e200_fs_err l_set_mtime(void *ctx, const char *path, int64_t mtime)
{
    (void)ctx;
    struct utimbuf t = {(time_t)mtime, (time_t)mtime};
    return utime(path, &t) == 0 ? E200_FS_OK : from_errno(errno);
}

static bool l_free_space(void *ctx, const char *path, uint64_t *out)
{
    (void)ctx;
    return e200_fs_local_free && e200_fs_local_free(path, out);
}

const e200_fs e200_fs_local = {
    .label = "Local",
    .ctx = NULL,
    .stat = l_stat,
    .list = l_list,
    .mkdir = l_mkdir,
    .rmdir = l_rmdir,
    .remove = l_remove,
    .rename = l_rename,
    .replace = l_replace,
    .open = l_open,
    .read = l_read,
    .write = l_write,
    .close = l_close,
    .set_mtime = l_set_mtime,
    .free_space = l_free_space,
};
