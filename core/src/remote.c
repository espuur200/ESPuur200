/* Filer's remote side (remote.h). */
#include "e200/remote.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    size_t name; /* offset in names */
    e200_fs_info info;
} rentry;

/* One directory's entries. */
typedef struct {
    char dir[E200_SFTP_PATH_MAX];
    rentry *items;
    size_t count, cap;
    char *names;
    size_t names_len, names_cap;
} listing;

typedef enum { R_IDLE, R_OPEN, R_LIST, R_CLOSE } read_step;

struct e200_remote {
    e200_fs fs;
    e200_ssh *ssh;
    char name[E200_REMOTE_NAME_MAX];
    char home[E200_SFTP_PATH_MAX];
    e200_remote_state state;
    e200_ssh_error error;
    unsigned home_id; /* the REALPATH sent for the home directory */

    /* The reading under way, and the one asked for next. */
    read_step step;
    unsigned id;
    int handle;
    e200_fs_err err;      /* how the reading went, for its end */
    bool superseded;      /* another was asked for: this one ends unreported */
    bool wanted;
    char want[E200_SFTP_PATH_MAX];
    listing cur, next;
    bool done;
    e200_fs_err done_err;
    char done_dir[E200_SFTP_PATH_MAX];
    unsigned char *buf; /* READDIR_MANY's answers */
};

/* ---- Listings ------------------------------------------------------------ */

static void listing_clear(listing *l)
{
    l->count = 0;
    l->names_len = 0;
}

static void listing_free(listing *l)
{
    free(l->items);
    free(l->names);
    memset(l, 0, sizeof *l);
}

static bool listing_add(listing *l, const char *name, size_t n, const e200_fs_info *info)
{
    if (l->count >= E200_REMOTE_MAX_ENTRIES) return true; /* dropped; the window says cut */
    if (l->count == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 64;
        rentry *items = realloc(l->items, cap * sizeof *items);
        if (!items) return false;
        l->items = items;
        l->cap = cap;
    }
    if (l->names_len + n + 1 > l->names_cap) {
        size_t cap = l->names_cap ? l->names_cap * 2 : 2048;
        while (cap < l->names_len + n + 1) cap *= 2;
        char *names = realloc(l->names, cap);
        if (!names) return false;
        l->names = names;
        l->names_cap = cap;
    }
    memcpy(l->names + l->names_len, name, n);
    l->names[l->names_len + n] = '\0';
    l->items[l->count].name = l->names_len;
    l->items[l->count].info = *info;
    l->count++;
    l->names_len += n + 1;
    return true;
}

/* The same directory, a trailing '/' aside. */
static bool same_dir(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    while (la > 1 && a[la - 1] == '/') la--;
    while (lb > 1 && b[lb - 1] == '/') lb--;
    return la == lb && memcmp(a, b, la) == 0;
}

/* ---- The file system ----------------------------------------------------- */

static e200_fs_err r_stat(void *ctx, const char *path, e200_fs_info *out)
{
    e200_remote *r = ctx;
    const listing *l = &r->cur;
    memset(out, 0, sizeof *out);
    if (!l->dir[0]) return E200_FS_MISSING;
    if (same_dir(path, l->dir)) {
        out->kind = E200_FS_DIR;
        return E200_FS_OK;
    }
    const char *slash = strrchr(path, '/');
    if (!slash) return E200_FS_MISSING;
    char parent[E200_SFTP_PATH_MAX];
    size_t n = slash == path ? 1 : (size_t)(slash - path);
    if (n >= sizeof parent) return E200_FS_MISSING;
    memcpy(parent, path, n);
    parent[n] = '\0';
    if (!same_dir(parent, l->dir)) return E200_FS_MISSING;
    for (size_t i = 0; i < l->count; i++)
        if (strcmp(l->names + l->items[i].name, slash + 1) == 0) {
            *out = l->items[i].info;
            return E200_FS_OK;
        }
    return E200_FS_MISSING;
}

static e200_fs_err r_list(void *ctx, const char *dir, e200_fs_entry_fn fn, void *arg)
{
    e200_remote *r = ctx;
    const listing *l = &r->cur;
    if (!l->dir[0] || !same_dir(dir, l->dir)) return E200_FS_IO; /* not read */
    for (size_t i = 0; i < l->count; i++)
        if (!fn(arg, l->names + l->items[i].name, &l->items[i].info)) break;
    return E200_FS_OK;
}

static e200_fs_err r_path(void *ctx, const char *path)
{
    (void)ctx;
    (void)path;
    return E200_FS_DENIED;
}

static e200_fs_err r_two(void *ctx, const char *a, const char *b)
{
    (void)ctx;
    (void)a;
    (void)b;
    return E200_FS_DENIED;
}

static void *r_open(void *ctx, const char *path, bool write, e200_fs_err *err)
{
    (void)ctx;
    (void)path;
    (void)write;
    *err = E200_FS_DENIED;
    return NULL;
}

static long r_read(void *ctx, void *file, void *buf, size_t n)
{
    (void)ctx;
    (void)file;
    (void)buf;
    (void)n;
    return -1;
}

static e200_fs_err r_write(void *ctx, void *file, const void *buf, size_t n)
{
    (void)ctx;
    (void)file;
    (void)buf;
    (void)n;
    return E200_FS_DENIED;
}

static e200_fs_err r_close(void *ctx, void *file)
{
    (void)ctx;
    (void)file;
    return E200_FS_DENIED;
}

static e200_fs_err r_set_mtime(void *ctx, const char *path, int64_t mtime)
{
    (void)ctx;
    (void)path;
    (void)mtime;
    return E200_FS_DENIED;
}

/* ---- The remote ---------------------------------------------------------- */

e200_remote *e200_remote_new(const e200_ssh_ops *ops, const e200_ssh_target *target,
                             const char *key_file, const char *known_hosts, const char *name)
{
    e200_remote *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->buf = malloc(E200_SFTP_DATA_MAX);
    r->ssh = r->buf ? e200_ssh_new_sftp(ops, target, key_file, known_hosts) : NULL;
    if (!r->ssh) {
        free(r->buf);
        free(r);
        return NULL;
    }
    snprintf(r->name, sizeof r->name, "%.*s", (int)sizeof r->name - 1, name ? name : target->host);
    r->fs = (e200_fs){
        .label = "Remote",
        .ctx = r,
        .stat = r_stat,
        .list = r_list,
        .mkdir = r_path,
        .rmdir = r_path,
        .remove = r_path,
        .rename = r_two,
        .replace = r_two,
        .open = r_open,
        .read = r_read,
        .write = r_write,
        .close = r_close,
        .set_mtime = r_set_mtime,
        .free_space = NULL,
    };
    return r;
}

void e200_remote_free(e200_remote *r)
{
    if (!r) return;
    e200_ssh_free(r->ssh);
    listing_free(&r->cur);
    listing_free(&r->next);
    free(r->buf);
    free(r);
}

e200_remote_state e200_remote_state_of(const e200_remote *r, e200_ssh_error *err)
{
    if (err) *err = r->error;
    return r->state;
}

e200_ssh *e200_remote_ssh(e200_remote *r)
{
    return r->ssh;
}

const char *e200_remote_name(const e200_remote *r)
{
    return r->name;
}

const char *e200_remote_home(const e200_remote *r)
{
    return r->home;
}

const e200_fs *e200_remote_fs(e200_remote *r)
{
    return &r->fs;
}

static unsigned req_send(e200_remote *r, e200_sftp_op op, const char *path, int handle, size_t len)
{
    e200_sftp_req q;
    memset(&q, 0, sizeof q);
    q.op = op;
    if (path) snprintf(q.path, sizeof q.path, "%s", path);
    q.handle = handle;
    q.len = len;
    return e200_ssh_sftp_send(r->ssh, &q, NULL);
}

bool e200_remote_read(e200_remote *r, const char *dir)
{
    if (r->state != E200_REMOTE_READY || strlen(dir) >= sizeof r->want) return false;
    strcpy(r->want, dir);
    r->wanted = true;
    if (r->step != R_IDLE) r->superseded = true;
    r->done = false;
    return true;
}

bool e200_remote_reading(const e200_remote *r)
{
    return r->step != R_IDLE || r->wanted;
}

bool e200_remote_read_done(e200_remote *r, e200_fs_err *err, const char **dir)
{
    if (!r->done) return false;
    r->done = false;
    if (err) *err = r->done_err;
    if (dir) *dir = r->done_dir;
    return true;
}

/* The reading ends: the new listing in place on success. */
static void finish(e200_remote *r)
{
    r->step = R_IDLE;
    if (r->superseded) {
        r->superseded = false;
        return;
    }
    if (r->err == E200_FS_OK) {
        listing t = r->cur;
        r->cur = r->next;
        r->next = t;
    }
    r->done = true;
    r->done_err = r->err;
    snprintf(r->done_dir, sizeof r->done_dir, "%s", r->next.dir[0] && r->err != E200_FS_OK
                                                       ? r->next.dir
                                                       : r->cur.dir);
}

/* After an answer, go on to closing (if a handle is open) or the end. */
static void close_or_finish(e200_remote *r)
{
    if (r->handle > 0) {
        r->id = req_send(r, E200_SFTP_CLOSE, NULL, r->handle, 0);
        r->handle = 0;
        if (r->id) {
            r->step = R_CLOSE;
            return;
        }
    }
    finish(r);
}

/* One step of the reading. True if it changed what is shown. */
static bool read_step_once(e200_remote *r)
{
    e200_sftp_req a;
    switch (r->step) {
    case R_IDLE:
        if (!r->wanted) return false;
        r->wanted = false;
        r->superseded = false;
        listing_clear(&r->next);
        snprintf(r->next.dir, sizeof r->next.dir, "%s", r->want);
        r->handle = 0;
        r->err = E200_FS_OK;
        r->id = req_send(r, E200_SFTP_OPENDIR, r->next.dir, 0, 0);
        if (!r->id) {
            r->err = E200_FS_LOST;
            finish(r);
            return true;
        }
        r->step = R_OPEN;
        return false;
    case R_OPEN:
        if (!e200_ssh_sftp_take(r->ssh, r->id, &a, NULL)) return false;
        if (a.err != E200_FS_OK) {
            r->err = a.err;
            finish(r);
            return true;
        }
        r->handle = a.handle;
        if (r->superseded) {
            close_or_finish(r);
            return false;
        }
        r->id = req_send(r, E200_SFTP_READDIR_MANY, r->next.dir, r->handle, E200_SFTP_DATA_MAX);
        if (!r->id) {
            r->err = E200_FS_LOST;
            r->handle = 0;
            finish(r);
            return true;
        }
        r->step = R_LIST;
        return false;
    case R_LIST: {
        if (!e200_ssh_sftp_take(r->ssh, r->id, &a, r->buf)) return false;
        if (a.err != E200_FS_OK) r->err = a.err;
        size_t pos = 0;
        e200_sftp_dirent d;
        const char *name;
        while (a.err == E200_FS_OK && (name = e200_sftp_dirent_next(r->buf, a.len, &pos, &d)))
            if (!listing_add(&r->next, name, d.name_len, &d.info)) {
                r->err = E200_FS_NO_MEMORY;
                break;
            }
        if (r->err != E200_FS_OK || a.end || r->superseded) {
            bool lost = r->err == E200_FS_LOST;
            if (lost) r->handle = 0; /* nothing to close it on */
            close_or_finish(r);
            return r->step == R_IDLE;
        }
        r->id = req_send(r, E200_SFTP_READDIR_MANY, r->next.dir, r->handle, E200_SFTP_DATA_MAX);
        if (!r->id) {
            r->err = E200_FS_LOST;
            r->handle = 0;
            finish(r);
            return true;
        }
        return false;
    }
    case R_CLOSE:
        if (!e200_ssh_sftp_take(r->ssh, r->id, &a, NULL)) return false;
        finish(r);
        return true;
    }
    return false;
}

static e200_remote_state from_ssh(e200_ssh_state st)
{
    switch (st) {
    case E200_SSH_ASK_HOST: return E200_REMOTE_ASK_HOST;
    case E200_SSH_ASK_PASSWORD: return E200_REMOTE_ASK_PASSWORD;
    case E200_SSH_ASK_PASSPHRASE: return E200_REMOTE_ASK_PASSPHRASE;
    case E200_SSH_CLOSED:
    case E200_SSH_FAILED: return E200_REMOTE_FAILED;
    default: return E200_REMOTE_CONNECTING;
    }
}

bool e200_remote_tick(e200_remote *r)
{
    if (r->state == E200_REMOTE_FAILED) return false;
    bool changed = false;
    e200_ssh_error err = E200_SSH_OK;
    e200_ssh_state st = e200_ssh_poll(r->ssh, &err);
    if (st != E200_SSH_OPEN) {
        e200_remote_state s = from_ssh(st);
        if (s == E200_REMOTE_FAILED && err == E200_SSH_OK) err = E200_SSH_ERR_BROKEN;
        if (s != r->state || err != r->error) changed = true;
        r->state = s;
        r->error = err;
        if (s == E200_REMOTE_FAILED && r->step != R_IDLE) {
            /* The reading under way ends with the connection. */
            r->err = E200_FS_LOST;
            r->handle = 0;
            finish(r);
        }
        return changed;
    }
    if (r->state != E200_REMOTE_READY) {
        /* Logged in: learn the home directory first. */
        if (r->state != E200_REMOTE_CONNECTING) {
            r->state = E200_REMOTE_CONNECTING;
            changed = true;
        }
        if (!r->home_id) r->home_id = req_send(r, E200_SFTP_REALPATH, ".", 0, 0);
        e200_sftp_req a;
        if (r->home_id && e200_ssh_sftp_take(r->ssh, r->home_id, &a, NULL)) {
            r->home_id = 0;
            if (a.err == E200_FS_LOST) return changed; /* the poll says so next */
            snprintf(r->home, sizeof r->home, "%s",
                     a.err == E200_FS_OK && a.name[0] == '/' ? a.name : "/");
            r->state = E200_REMOTE_READY;
            changed = true;
        }
        if (r->state != E200_REMOTE_READY) return changed;
    }
    /* A few steps a tick: each waits on its answer. */
    for (int i = 0; i < 4; i++) changed |= read_step_once(r);
    return changed;
}
