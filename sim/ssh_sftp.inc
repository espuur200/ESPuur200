/* SFTP for e200_ssh_ops on libssh2 in non-blocking mode, shared by the
 * simulator (sim_ssh.c) and the device (port/components/e200port/hal_ssh.c),
 * which include it after defining:
 *
 *   SFTP_OPEN_MAX   the most handles open at once
 *   session         with LIBSSH2_SESSION *s, LIBSSH2_SFTP *sftp and
 *                   LIBSSH2_SFTP_HANDLE *handles[SFTP_OPEN_MAX]
 *   now_ms()        milliseconds, as a deadline is counted
 *   wait_sock(ss, deadline), would_block(ss) and AGAIN(ss, deadline, rc, expr)
 *
 * Every call is retried while libssh2 asks to wait, up to the caller's
 * limit; a call that runs out of time, or a session error, is LOST. The
 * handles are kept here as well, so that stopping SFTP closes what its
 * user left open. */

static e200_fs_err sftp_err(const session *ss, long rc)
{
    if (rc == LIBSSH2_ERROR_SFTP_PROTOCOL) {
        switch (libssh2_sftp_last_error(ss->sftp)) {
        case LIBSSH2_FX_NO_SUCH_FILE:
        case LIBSSH2_FX_NO_SUCH_PATH:
        case LIBSSH2_FX_NOT_A_DIRECTORY: return E200_FS_MISSING;
        case LIBSSH2_FX_PERMISSION_DENIED:
        case LIBSSH2_FX_WRITE_PROTECT:
        case LIBSSH2_FX_LOCK_CONFLICT: return E200_FS_DENIED;
        case LIBSSH2_FX_FILE_ALREADY_EXISTS: return E200_FS_EXISTS;
        case LIBSSH2_FX_DIR_NOT_EMPTY: return E200_FS_NOT_EMPTY;
        case LIBSSH2_FX_NO_SPACE_ON_FILESYSTEM:
        case LIBSSH2_FX_QUOTA_EXCEEDED: return E200_FS_FULL;
        case LIBSSH2_FX_INVALID_FILENAME:
        case LIBSSH2_FX_LINK_LOOP: return E200_FS_BAD_NAME;
        default: return E200_FS_IO;
        }
    }
    if (rc == LIBSSH2_ERROR_BUFFER_TOO_SMALL) return E200_FS_BAD_NAME;
    if (rc == LIBSSH2_ERROR_ALLOC) return E200_FS_NO_MEMORY;
    return E200_FS_LOST; /* the session, or time ran out */
}

static bool ssh_sftp_start(void *ptr, int timeout_ms)
{
    session *ss = ptr;
    if (ss->sftp) return true;
    long long deadline = now_ms() + timeout_ms;
    while (!(ss->sftp = libssh2_sftp_init(ss->s)) && would_block(ss) && wait_sock(ss, deadline)) {
    }
    return ss->sftp != NULL;
}

static void ssh_sftp_stop(void *ptr, int timeout_ms)
{
    session *ss = ptr;
    if (!ss->sftp) return;
    long long deadline = now_ms() + timeout_ms;
    int rc;
    for (int i = 0; i < SFTP_OPEN_MAX; i++) {
        if (!ss->handles[i]) continue;
        AGAIN(ss, deadline, rc, libssh2_sftp_close_handle(ss->handles[i]));
        ss->handles[i] = NULL;
    }
    AGAIN(ss, deadline, rc, libssh2_sftp_shutdown(ss->sftp));
    (void)rc;
    ss->sftp = NULL;
}

static void attrs_info(const LIBSSH2_SFTP_ATTRIBUTES *a, e200_fs_info *out)
{
    memset(out, 0, sizeof *out);
    out->kind = E200_FS_OTHER;
    if (a->flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) {
        unsigned long type = a->permissions & LIBSSH2_SFTP_S_IFMT;
        if (type == LIBSSH2_SFTP_S_IFDIR) out->kind = E200_FS_DIR;
        else if (type == LIBSSH2_SFTP_S_IFREG) out->kind = E200_FS_FILE;
        else if (type == LIBSSH2_SFTP_S_IFLNK) out->kind = E200_FS_LINK;
    }
    if (a->flags & LIBSSH2_SFTP_ATTR_SIZE) out->size = (uint64_t)a->filesize;
    if (a->flags & LIBSSH2_SFTP_ATTR_ACMODTIME) out->mtime = (int64_t)a->mtime;
}

static unsigned len_of(const char *s)
{
    return (unsigned)strlen(s);
}

static e200_fs_err ssh_sftp_stat(void *ptr, const char *path, bool follow, e200_fs_info *out,
                                 int timeout_ms)
{
    session *ss = ptr;
    if (!ss->sftp) return E200_FS_LOST;
    long long deadline = now_ms() + timeout_ms;
    LIBSSH2_SFTP_ATTRIBUTES a;
    memset(&a, 0, sizeof a);
    int rc;
    AGAIN(ss, deadline, rc,
          libssh2_sftp_stat_ex(ss->sftp, path, len_of(path),
                               follow ? LIBSSH2_SFTP_STAT : LIBSSH2_SFTP_LSTAT, &a));
    if (rc != 0) return sftp_err(ss, rc);
    attrs_info(&a, out);
    return E200_FS_OK;
}

static e200_fs_err ssh_sftp_realpath(void *ptr, const char *path, char *out, size_t cap,
                                     int timeout_ms)
{
    session *ss = ptr;
    if (!ss->sftp) return E200_FS_LOST;
    if (cap < 2) return E200_FS_BAD_NAME;
    long long deadline = now_ms() + timeout_ms;
    int rc;
    AGAIN(ss, deadline, rc,
          libssh2_sftp_symlink_ex(ss->sftp, path, len_of(path), out, (unsigned)(cap - 1),
                                  LIBSSH2_SFTP_REALPATH));
    if (rc < 0) return sftp_err(ss, rc);
    out[rc] = '\0';
    return E200_FS_OK;
}

static void *open_any(session *ss, const char *path, unsigned long flags, long mode, int type,
                      e200_fs_err *err, int timeout_ms)
{
    if (!ss->sftp) {
        *err = E200_FS_LOST;
        return NULL;
    }
    int at = -1;
    for (int i = 0; i < SFTP_OPEN_MAX && at < 0; i++)
        if (!ss->handles[i]) at = i;
    if (at < 0) {
        *err = E200_FS_NO_MEMORY;
        return NULL;
    }
    long long deadline = now_ms() + timeout_ms;
    LIBSSH2_SFTP_HANDLE *h;
    while (!(h = libssh2_sftp_open_ex(ss->sftp, path, len_of(path), flags, mode, type)) &&
           would_block(ss) && wait_sock(ss, deadline)) {
    }
    if (!h) {
        *err = sftp_err(ss, libssh2_session_last_errno(ss->s));
        return NULL;
    }
    ss->handles[at] = h;
    *err = E200_FS_OK;
    return h;
}

static void *ssh_sftp_opendir(void *ptr, const char *path, e200_fs_err *err, int timeout_ms)
{
    return open_any(ptr, path, 0, 0, LIBSSH2_SFTP_OPENDIR, err, timeout_ms);
}

static e200_fs_err ssh_sftp_readdir(void *ptr, void *dir, char *name, size_t cap,
                                    e200_fs_info *info, bool *end, int timeout_ms)
{
    session *ss = ptr;
    if (!ss->sftp) return E200_FS_LOST;
    if (cap < 2) return E200_FS_BAD_NAME;
    long long deadline = now_ms() + timeout_ms;
    LIBSSH2_SFTP_ATTRIBUTES a;
    memset(&a, 0, sizeof a);
    int rc;
    AGAIN(ss, deadline, rc, libssh2_sftp_readdir_ex(dir, name, cap - 1, NULL, 0, &a));
    if (rc < 0) return sftp_err(ss, rc);
    name[rc] = '\0';
    *end = rc == 0;
    attrs_info(&a, info);
    return E200_FS_OK;
}

static void *ssh_sftp_open(void *ptr, const char *path, bool write, e200_fs_err *err,
                           int timeout_ms)
{
    unsigned long flags =
        write ? LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC : LIBSSH2_FXF_READ;
    long mode = LIBSSH2_SFTP_S_IRUSR | LIBSSH2_SFTP_S_IWUSR | LIBSSH2_SFTP_S_IRGRP |
                LIBSSH2_SFTP_S_IROTH; /* 0644, less the server's umask */
    return open_any(ptr, path, flags, mode, LIBSSH2_SFTP_OPENFILE, err, timeout_ms);
}

static e200_fs_err ssh_sftp_read(void *ptr, void *file, void *buf, size_t cap, size_t *got,
                                 int timeout_ms)
{
    session *ss = ptr;
    long long deadline = now_ms() + timeout_ms;
    ssize_t n;
    AGAIN(ss, deadline, n, libssh2_sftp_read(file, buf, cap));
    if (n < 0) return sftp_err(ss, (long)n);
    *got = (size_t)n;
    return E200_FS_OK;
}

static e200_fs_err ssh_sftp_write(void *ptr, void *file, const void *buf, size_t n,
                                  int timeout_ms)
{
    session *ss = ptr;
    long long deadline = now_ms() + timeout_ms;
    const char *p = buf;
    size_t done = 0;
    while (done < n) {
        /* libssh2 sends ahead and returns what the server has acknowledged;
         * the rest is passed again and not sent twice. */
        ssize_t w;
        AGAIN(ss, deadline, w, libssh2_sftp_write(file, p + done, n - done));
        if (w < 0) return sftp_err(ss, (long)w);
        done += (size_t)w;
    }
    return E200_FS_OK;
}

static e200_fs_err ssh_sftp_close(void *ptr, void *handle, int timeout_ms)
{
    session *ss = ptr;
    for (int i = 0; i < SFTP_OPEN_MAX; i++)
        if (ss->handles[i] == handle) ss->handles[i] = NULL;
    long long deadline = now_ms() + timeout_ms;
    int rc;
    AGAIN(ss, deadline, rc, libssh2_sftp_close_handle(handle));
    return rc == 0 ? E200_FS_OK : sftp_err(ss, rc);
}

static e200_fs_err ssh_sftp_set_mtime(void *ptr, const char *path, int64_t mtime, int timeout_ms)
{
    session *ss = ptr;
    if (!ss->sftp) return E200_FS_LOST;
    long long deadline = now_ms() + timeout_ms;
    LIBSSH2_SFTP_ATTRIBUTES a;
    memset(&a, 0, sizeof a);
    a.flags = LIBSSH2_SFTP_ATTR_ACMODTIME;
    /* SFTP version 3 has 32-bit times. */
    a.atime = a.mtime = (unsigned long)(mtime < 0 ? 0 : mtime > 0xFFFFFFFFLL ? 0xFFFFFFFFLL : mtime);
    int rc;
    AGAIN(ss, deadline, rc,
          libssh2_sftp_stat_ex(ss->sftp, path, len_of(path), LIBSSH2_SFTP_SETSTAT, &a));
    return rc == 0 ? E200_FS_OK : sftp_err(ss, rc);
}

static e200_fs_err plain_rename(session *ss, const char *from, const char *to,
                                long long deadline)
{
    int rc;
    /* Version 3 sends no flags: the server's own rename, which on OpenSSH
     * refuses an existing target. */
    AGAIN(ss, deadline, rc,
          libssh2_sftp_rename_ex(ss->sftp, from, len_of(from), to, len_of(to), 0));
    return rc == 0 ? E200_FS_OK : sftp_err(ss, rc);
}

static e200_fs_err remove_path(session *ss, const char *path, long long deadline)
{
    int rc;
    AGAIN(ss, deadline, rc, libssh2_sftp_unlink_ex(ss->sftp, path, len_of(path)));
    return rc == 0 ? E200_FS_OK : sftp_err(ss, rc);
}

static e200_fs_err ssh_sftp_rename(void *ptr, const char *from, const char *to, bool overwrite,
                                   int timeout_ms)
{
    session *ss = ptr;
    if (!ss->sftp) return E200_FS_LOST;
    long long deadline = now_ms() + timeout_ms;
    if (!overwrite) return plain_rename(ss, from, to, deadline);
    int rc;
#if LIBSSH2_VERSION_NUM >= 0x010b01
    /* OpenSSH's posix-rename: rename(2) on the server, atomic. */
    AGAIN(ss, deadline, rc,
          libssh2_sftp_posix_rename_ex(ss->sftp, from, len_of(from), to, len_of(to)));
    if (rc == 0) return E200_FS_OK;
    if (rc != LIBSSH2_ERROR_SFTP_PROTOCOL) return sftp_err(ss, rc);
    /* Refused, or a server without the extension: as below. */
#endif
    /* Without posix-rename (libssh2 before 1.11.1): the old file is moved
     * aside first, so that an interruption leaves it as .NAME.e200old. */
    e200_fs_err err = plain_rename(ss, from, to, deadline);
    if (err != E200_FS_IO) return err;
    LIBSSH2_SFTP_ATTRIBUTES a;
    memset(&a, 0, sizeof a);
    AGAIN(ss, deadline, rc,
          libssh2_sftp_stat_ex(ss->sftp, to, len_of(to), LIBSSH2_SFTP_LSTAT, &a));
    if (rc != 0) return rc == LIBSSH2_ERROR_SFTP_PROTOCOL ? err : sftp_err(ss, rc);
    char aside[1100];
    const char *slash = strrchr(to, '/');
    size_t dir_len = slash ? (size_t)(slash - to) + 1 : 0;
    if (snprintf(aside, sizeof aside, "%.*s.%s.e200old", (int)dir_len, to,
                 to + dir_len) >= (int)sizeof aside)
        return E200_FS_BAD_NAME;
    remove_path(ss, aside, deadline);
    err = plain_rename(ss, to, aside, deadline);
    if (err != E200_FS_OK) return err;
    err = plain_rename(ss, from, to, deadline);
    if (err != E200_FS_OK) {
        plain_rename(ss, aside, to, deadline);
        return err;
    }
    remove_path(ss, aside, deadline);
    return E200_FS_OK;
}

static e200_fs_err ssh_sftp_remove(void *ptr, const char *path, int timeout_ms)
{
    session *ss = ptr;
    if (!ss->sftp) return E200_FS_LOST;
    return remove_path(ss, path, now_ms() + timeout_ms);
}

static e200_fs_err ssh_sftp_mkdir(void *ptr, const char *path, int timeout_ms)
{
    session *ss = ptr;
    if (!ss->sftp) return E200_FS_LOST;
    long long deadline = now_ms() + timeout_ms;
    int rc;
    AGAIN(ss, deadline, rc,
          libssh2_sftp_mkdir_ex(ss->sftp, path, len_of(path),
                                LIBSSH2_SFTP_S_IRWXU | LIBSSH2_SFTP_S_IRGRP |
                                    LIBSSH2_SFTP_S_IXGRP | LIBSSH2_SFTP_S_IROTH |
                                    LIBSSH2_SFTP_S_IXOTH));
    return rc == 0 ? E200_FS_OK : sftp_err(ss, rc);
}

static e200_fs_err ssh_sftp_rmdir(void *ptr, const char *path, int timeout_ms)
{
    session *ss = ptr;
    if (!ss->sftp) return E200_FS_LOST;
    long long deadline = now_ms() + timeout_ms;
    int rc;
    AGAIN(ss, deadline, rc, libssh2_sftp_rmdir_ex(ss->sftp, path, len_of(path)));
    return rc == 0 ? E200_FS_OK : sftp_err(ss, rc);
}

/* The shell's channel alone. */
static void ssh_close_shell(void *ptr, int timeout_ms)
{
    session *ss = ptr;
    if (!ss->ch) return;
    long long deadline = now_ms() + timeout_ms;
    int rc;
    AGAIN(ss, deadline, rc, libssh2_channel_close(ss->ch));
    AGAIN(ss, deadline, rc, libssh2_channel_free(ss->ch));
    (void)rc;
    ss->ch = NULL;
}
