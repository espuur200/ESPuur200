#define _POSIX_C_SOURCE 200809L

#include "e200/safefile.h"

#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "e200/vault.h"

int (*e200_safe_rename)(const char *from, const char *to) = rename;

static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/* path + suffix into out (E200_PATH_MAX bytes). */
static bool with_suffix(char *out, const char *path, const char *suffix)
{
    size_t n = strlen(path), s = strlen(suffix);
    if (n + s + 1 > E200_PATH_MAX) return false;
    memcpy(out, path, n);
    memcpy(out + n, suffix, s + 1);
    return true;
}

FILE *e200_safe_begin(const char *path)
{
    char tmp[E200_PATH_MAX];
    if (!with_suffix(tmp, path, E200_SAFE_NEW)) return NULL;
    return fopen(tmp, "wb");
}

bool e200_safe_finish(FILE *f, const char *path, bool ok)
{
    char tmp[E200_PATH_MAX], old[E200_PATH_MAX];
    bool names = with_suffix(tmp, path, E200_SAFE_NEW) && with_suffix(old, path, E200_SAFE_OLD);
    if (fflush(f) != 0) ok = false;
    /* The data must be on storage before any name points at it. */
    if (ok && fsync(fileno(f)) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!names) return false;
    if (!ok) {
        remove(tmp);
        return false;
    }
    if (e200_safe_rename(tmp, path) == 0) return true;

    /* FAT will not rename onto an existing file: move the target aside,
     * put the new file in place, then drop the old one. */
    if (!exists(path)) {
        remove(tmp);
        return false;
    }
    remove(old); /* a leftover from an earlier failure */
    if (e200_safe_rename(path, old) != 0) {
        remove(tmp);
        return false;
    }
    if (e200_safe_rename(tmp, path) != 0) {
        /* Put the old file back; if even that fails, recovery will. */
        if (e200_safe_rename(old, path) == 0) remove(tmp);
        return false;
    }
    remove(old);
    return true;
}

bool e200_safe_recover(const char *path)
{
    char tmp[E200_PATH_MAX], old[E200_PATH_MAX];
    if (!with_suffix(tmp, path, E200_SAFE_NEW) || !with_suffix(old, path, E200_SAFE_OLD))
        return true; /* no leftover can have such a name */
    bool has_new = exists(tmp), has_old = exists(old);
    if (!has_new && !has_old) return true;
    if (exists(path)) {
        /* Removing what is left over can fail too; it is tried again next
         * time, and the file itself is whole. */
        if (has_new) remove(tmp);
        if (has_old) remove(old);
        return true;
    }
    if (has_new) {
        if (e200_safe_rename(tmp, path) != 0) return false;
        if (has_old) remove(old);
        return true;
    }
    return e200_safe_rename(old, path) == 0;
}

size_t e200_safe_leftover(const char *name)
{
    static const char *const suffixes[] = {E200_SAFE_NEW, E200_SAFE_OLD};
    size_t n = strlen(name);
    for (size_t i = 0; i < sizeof suffixes / sizeof *suffixes; i++) {
        size_t s = strlen(suffixes[i]);
        if (n > s && strcmp(name + n - s, suffixes[i]) == 0) return n - s;
    }
    return 0;
}
