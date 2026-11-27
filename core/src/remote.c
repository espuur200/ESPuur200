/* Filer's remote side (remote.h). */
#include "e200/remote.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Data requests a file keeps in flight: writes not yet acknowledged, or
 * reads asked for ahead of the caller. */
#define AHEAD 4
/* Requests whose answers no one will take (a call not made again). */
#define ORPHANS (2 * E200_SFTP_QUEUE)
/* Files closed in the background whose caller has not come back: the
 * oldest beyond this many are forgotten. */
#define CLOSED_KEPT 16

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

/* Reading one directory: OPENDIR, READDIR_MANY until the end, CLOSE. */
typedef struct {
    read_step step;
    bool sent;       /* the step's request is out (else it waits for room) */
    unsigned id;
    int handle;
    e200_fs_err err; /* how it went, for its end */
    bool superseded; /* another was asked for: this one ends unreported */
    bool wanted;
    char want[E200_SFTP_PATH_MAX];
    listing cur, next;
    bool done;
    e200_fs_err done_err;
    char done_dir[E200_SFTP_PATH_MAX];
} reader;

/* A file or directory open for a caller (fs.h's file). */
typedef struct rfile {
    struct rfile *next;
    bool write;
    int handle;
    unsigned ids[AHEAD]; /* data requests in flight, oldest first */
    int n;
    size_t len;     /* each READ's length */
    bool eof;
    e200_fs_err err; /* the first error; kept */
    bool closing;   /* close was called: the rest is the remote's to finish */
    unsigned close_id;
    bool closed;    /* finished, waiting for the caller to come back */
    e200_fs_err result;
} rfile;

typedef struct {
    unsigned id;
    e200_sftp_op op;
} orphan;

struct e200_remote {
    e200_fs fs;
    e200_ssh *ssh;
    char name[E200_REMOTE_NAME_MAX];
    char home[E200_SFTP_PATH_MAX];
    e200_remote_state state;
    e200_ssh_error error;
    unsigned home_id; /* the REALPATH sent for the home directory */

    reader win; /* the window's directory */
    reader job; /* directories a job lists */
    unsigned char *buf; /* READDIR_MANY's answers */

    /* The call under way (fs.h: made again with the same arguments). */
    bool call_used, call_sent;
    e200_sftp_req call;
    unsigned call_id;

    orphan orphans[ORPHANS];
    int norphans;
    rfile *files;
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

/* ---- Sending ------------------------------------------------------------- */

static bool sftp_up(e200_remote *r)
{
    return r->state == E200_REMOTE_READY && e200_ssh_poll(r->ssh, NULL) == E200_SSH_OPEN;
}

/* What a request that could not be sent means: wait for room, or lost. */
static e200_fs_err no_room(e200_remote *r)
{
    return sftp_up(r) ? E200_FS_AGAIN : E200_FS_LOST;
}

static unsigned send_op(e200_remote *r, e200_sftp_op op, const char *path, int handle,
                        size_t len, const void *data)
{
    e200_sftp_req q;
    memset(&q, 0, sizeof q);
    q.op = op;
    if (path) snprintf(q.path, sizeof q.path, "%s", path);
    q.handle = handle;
    q.len = len;
    return e200_ssh_sftp_send(r->ssh, &q, data);
}

static void add_orphan(e200_remote *r, unsigned id, e200_sftp_op op)
{
    if (!id) return;
    if (r->norphans == ORPHANS) {
        /* Cannot happen with the queue's size; drop the oldest. */
        memmove(r->orphans, r->orphans + 1, sizeof r->orphans - sizeof r->orphans[0]);
        r->norphans--;
    }
    r->orphans[r->norphans++] = (orphan){id, op};
}

/* Take the answers no one waits for; a handle opened for no one is
 * closed. */
static void reap_orphans(e200_remote *r)
{
    for (int i = 0; i < r->norphans;) {
        e200_sftp_req a;
        orphan *o = &r->orphans[i];
        if (!e200_ssh_sftp_take(r->ssh, o->id, &a, NULL)) {
            i++;
            continue;
        }
        bool opened = (o->op == E200_SFTP_OPEN_READ || o->op == E200_SFTP_OPEN_WRITE ||
                       o->op == E200_SFTP_OPENDIR) &&
                      a.err == E200_FS_OK;
        unsigned close_id = opened ? send_op(r, E200_SFTP_CLOSE, NULL, a.handle, 0, NULL) : 0;
        if (close_id) {
            *o = (orphan){close_id, E200_SFTP_CLOSE};
            i++;
        } else {
            r->orphans[i] = r->orphans[--r->norphans];
        }
    }
}

/* ---- Calls --------------------------------------------------------------- */

static bool same_call(const e200_sftp_req *a, const e200_sftp_req *b)
{
    return a->op == b->op && a->handle == b->handle && a->mtime == b->mtime &&
           strcmp(a->path, b->path) == 0 && strcmp(a->path2, b->path2) == 0;
}

static bool send_call(e200_remote *r)
{
    if (r->call_sent) return true;
    r->call_id = e200_ssh_sftp_send(r->ssh, &r->call, NULL);
    r->call_sent = r->call_id != 0;
    return r->call_sent;
}

/* One request a caller makes again until answered (fs.h). A different
 * call while one is out leaves that one's answer to be dropped; one not
 * yet sent goes first. */
static e200_fs_err call(e200_remote *r, e200_sftp_op op, const char *path, const char *path2,
                        int64_t mtime, e200_sftp_req *answer)
{
    e200_sftp_req want;
    memset(&want, 0, sizeof want);
    want.op = op;
    if (strlen(path) >= sizeof want.path || (path2 && strlen(path2) >= sizeof want.path2))
        return E200_FS_BAD_NAME;
    strcpy(want.path, path);
    if (path2) strcpy(want.path2, path2);
    want.mtime = mtime;
    reap_orphans(r);
    if (r->call_used && !same_call(&r->call, &want)) {
        if (!send_call(r)) return no_room(r);
        add_orphan(r, r->call_id, r->call.op);
        r->call_used = false;
    }
    if (!r->call_used) {
        r->call = want;
        r->call_used = true;
        r->call_sent = false;
    }
    if (!send_call(r)) return no_room(r);
    e200_sftp_req a;
    if (!e200_ssh_sftp_take(r->ssh, r->call_id, &a, NULL)) return E200_FS_AGAIN;
    r->call_used = false;
    if (answer) *answer = a;
    return a.err;
}

/* ---- Reading directories ------------------------------------------------- */

/* The reading ends: the new listing in place on success. */
static void finish(reader *d)
{
    d->step = R_IDLE;
    d->sent = false;
    if (d->superseded) {
        d->superseded = false;
        return;
    }
    if (d->err == E200_FS_OK) {
        listing t = d->cur;
        d->cur = d->next;
        d->next = t;
    }
    d->done = true;
    d->done_err = d->err;
    snprintf(d->done_dir, sizeof d->done_dir, "%s",
             d->err != E200_FS_OK ? d->next.dir : d->cur.dir);
}

/* Send the step's request if not yet out. False if it must wait (or the
 * reading ended, lost). */
static bool send_step(e200_remote *r, reader *d)
{
    if (d->sent) return true;
    switch (d->step) {
    case R_OPEN: d->id = send_op(r, E200_SFTP_OPENDIR, d->next.dir, 0, 0, NULL); break;
    case R_LIST:
        d->id = send_op(r, E200_SFTP_READDIR_MANY, d->next.dir, d->handle, E200_SFTP_DATA_MAX, NULL);
        break;
    case R_CLOSE: d->id = send_op(r, E200_SFTP_CLOSE, NULL, d->handle, 0, NULL); break;
    default: return false;
    }
    d->sent = d->id != 0;
    if (!d->sent && no_room(r) == E200_FS_LOST) {
        d->err = E200_FS_LOST;
        finish(d);
    }
    return d->sent;
}

/* After the last answer: close the directory, or end. */
static void close_or_finish(reader *d)
{
    if (d->handle > 0 && d->err != E200_FS_LOST) {
        d->step = R_CLOSE;
        d->sent = false;
        return;
    }
    finish(d);
}

/* One step of a reading. True if it ended. */
static bool read_once(e200_remote *r, reader *d)
{
    e200_sftp_req a;
    if (d->step == R_IDLE) {
        if (!d->wanted) return false;
        d->wanted = false;
        d->superseded = false;
        listing_clear(&d->next);
        snprintf(d->next.dir, sizeof d->next.dir, "%s", d->want);
        d->handle = 0;
        d->err = E200_FS_OK;
        d->step = R_OPEN;
        d->sent = false;
    }
    if (!send_step(r, d)) return d->step == R_IDLE;
    switch (d->step) {
    case R_OPEN:
        if (!e200_ssh_sftp_take(r->ssh, d->id, &a, NULL)) return false;
        d->sent = false;
        if (a.err != E200_FS_OK) {
            d->err = a.err;
            finish(d);
            return true;
        }
        d->handle = a.handle;
        if (d->superseded) {
            close_or_finish(d);
            return false;
        }
        d->step = R_LIST;
        return false;
    case R_LIST: {
        if (!e200_ssh_sftp_take(r->ssh, d->id, &a, r->buf)) return false;
        d->sent = false;
        if (a.err != E200_FS_OK) d->err = a.err;
        size_t pos = 0;
        e200_sftp_dirent e;
        const char *name;
        while (a.err == E200_FS_OK && (name = e200_sftp_dirent_next(r->buf, a.len, &pos, &e)))
            if (!listing_add(&d->next, name, e.name_len, &e.info)) {
                d->err = E200_FS_NO_MEMORY;
                break;
            }
        if (d->err != E200_FS_OK || a.end || d->superseded) {
            close_or_finish(d);
            return d->step == R_IDLE;
        }
        return false;
    }
    case R_CLOSE:
        if (!e200_ssh_sftp_take(r->ssh, d->id, &a, NULL)) return false;
        d->handle = 0;
        finish(d);
        return true;
    default: return false;
    }
}

static bool read_start(reader *d, const char *dir)
{
    if (strlen(dir) >= sizeof d->want) return false;
    strcpy(d->want, dir);
    d->wanted = true;
    if (d->step != R_IDLE) d->superseded = true;
    d->done = false;
    return true;
}

/* A few steps: each waits on its answer. True if a reading ended. */
static bool read_some(e200_remote *r, reader *d)
{
    bool ended = false;
    for (int i = 0; i < 4; i++) ended |= read_once(r, d);
    return ended;
}

/* The connection is gone: a reading under way ends. */
static void read_lost(reader *d)
{
    if (d->step == R_IDLE) return;
    d->err = E200_FS_LOST;
    d->handle = 0;
    finish(d);
}

/* ---- Files --------------------------------------------------------------- */

static void file_unlink(e200_remote *r, rfile *f)
{
    for (rfile **p = &r->files; *p; p = &(*p)->next)
        if (*p == f) {
            *p = f->next;
            break;
        }
    free(f);
}

/* Take the oldest data request's answer into data (may be NULL). */
static bool take_oldest(e200_remote *r, rfile *f, e200_sftp_req *a, void *data)
{
    if (f->n == 0 || !e200_ssh_sftp_take(r->ssh, f->ids[0], a, data)) return false;
    memmove(f->ids, f->ids + 1, (size_t)(f->n - 1) * sizeof f->ids[0]);
    f->n--;
    return true;
}

/* Carry a close on: the data in flight, then CLOSE. AGAIN until done. */
static e200_fs_err close_step(e200_remote *r, rfile *f)
{
    if (f->closed) return f->result;
    e200_sftp_req a;
    while (f->n) {
        if (!take_oldest(r, f, &a, NULL)) return no_room(r) == E200_FS_LOST ? E200_FS_LOST
                                                                             : E200_FS_AGAIN;
        if (f->write && a.err != E200_FS_OK && f->err == E200_FS_OK) f->err = a.err;
    }
    if (!f->close_id && f->err != E200_FS_LOST) {
        f->close_id = send_op(r, E200_SFTP_CLOSE, NULL, f->handle, 0, NULL);
        if (!f->close_id) {
            e200_fs_err e = no_room(r);
            if (e == E200_FS_AGAIN) return e;
            f->err = e;
        }
    }
    e200_fs_err result = f->err;
    if (f->close_id) {
        if (!e200_ssh_sftp_take(r->ssh, f->close_id, &a, NULL)) return E200_FS_AGAIN;
        if (result == E200_FS_OK) result = a.err;
    }
    f->closed = true;
    f->result = result;
    return result;
}

/* Background closes; the oldest finished ones forgotten. */
static void files_tick(e200_remote *r)
{
    int finished = 0;
    for (rfile *f = r->files, *nx; f; f = nx) {
        nx = f->next;
        if (f->closing && !f->closed) close_step(r, f);
        if (f->closed && ++finished > CLOSED_KEPT) file_unlink(r, f);
    }
}

/* ---- The file system ----------------------------------------------------- */

static e200_fs_err r_stat(void *ctx, const char *path, e200_fs_info *out)
{
    e200_remote *r = ctx;
    memset(out, 0, sizeof *out);
    /* The window's own directory, known: Filer's window needs it at once. */
    if (r->win.cur.dir[0] && same_dir(path, r->win.cur.dir)) {
        out->kind = E200_FS_DIR;
        return E200_FS_OK;
    }
    e200_sftp_req a;
    e200_fs_err err = call(r, E200_SFTP_STAT_LINK, path, NULL, 0, &a);
    if (err == E200_FS_OK) *out = a.info;
    return err;
}

static e200_fs_err serve(const listing *l, e200_fs_entry_fn fn, void *arg)
{
    for (size_t i = 0; i < l->count; i++)
        if (!fn(arg, l->names + l->items[i].name, &l->items[i].info)) break;
    return E200_FS_OK;
}

static e200_fs_err r_list(void *ctx, const char *dir, e200_fs_entry_fn fn, void *arg)
{
    e200_remote *r = ctx;
    /* The window's directory, as last read. */
    if (r->win.cur.dir[0] && same_dir(dir, r->win.cur.dir) && r->win.step == R_IDLE &&
        !r->win.wanted)
        return serve(&r->win.cur, fn, arg);
    /* Another: read for the caller, handed over once. */
    reader *d = &r->job;
    if (d->done && same_dir(d->done_dir, dir)) {
        d->done = false;
        if (d->done_err != E200_FS_OK) return d->done_err;
        return serve(&d->cur, fn, arg);
    }
    if (!sftp_up(r)) return E200_FS_LOST;
    if (!(d->wanted || d->step != R_IDLE) || !same_dir(d->want, dir)) {
        if (!read_start(d, dir)) return E200_FS_BAD_NAME;
    }
    read_some(r, d);
    if (d->done && same_dir(d->done_dir, dir)) return r_list(ctx, dir, fn, arg);
    return E200_FS_AGAIN;
}

static e200_fs_err r_mkdir(void *ctx, const char *path)
{
    return call(ctx, E200_SFTP_MKDIR, path, NULL, 0, NULL);
}

static e200_fs_err r_rmdir(void *ctx, const char *path)
{
    return call(ctx, E200_SFTP_RMDIR, path, NULL, 0, NULL);
}

static e200_fs_err r_remove(void *ctx, const char *path)
{
    return call(ctx, E200_SFTP_REMOVE, path, NULL, 0, NULL);
}

static e200_fs_err r_rename(void *ctx, const char *from, const char *to)
{
    return call(ctx, E200_SFTP_RENAME, from, to, 0, NULL);
}

static e200_fs_err r_replace(void *ctx, const char *tmp, const char *path)
{
    return call(ctx, E200_SFTP_REPLACE, tmp, path, 0, NULL);
}

static e200_fs_err r_set_mtime(void *ctx, const char *path, int64_t mtime)
{
    return call(ctx, E200_SFTP_SET_MTIME, path, NULL, mtime, NULL);
}

static void *r_open(void *ctx, const char *path, bool write, e200_fs_err *err)
{
    e200_remote *r = ctx;
    rfile *f = calloc(1, sizeof *f);
    if (!f) {
        *err = E200_FS_NO_MEMORY;
        return NULL;
    }
    e200_sftp_req a;
    *err = call(r, write ? E200_SFTP_OPEN_WRITE : E200_SFTP_OPEN_READ, path, NULL, 0, &a);
    if (*err != E200_FS_OK) {
        free(f);
        return NULL;
    }
    f->write = write;
    f->handle = a.handle;
    f->next = r->files;
    r->files = f;
    return f;
}

static long r_read(void *ctx, void *file, void *buf, size_t n)
{
    e200_remote *r = ctx;
    rfile *f = file;
    if (f->err) return -(long)f->err;
    if (!f->len) f->len = n < E200_SFTP_DATA_MAX ? n : E200_SFTP_DATA_MAX;
    if (n < f->len) {
        f->err = E200_FS_IO; /* reads are asked for ahead at the first length */
        return -(long)f->err;
    }
    reap_orphans(r);
    while (!f->eof && f->n < AHEAD) {
        unsigned id = send_op(r, E200_SFTP_READ, NULL, f->handle, f->len, NULL);
        if (!id) break;
        f->ids[f->n++] = id;
    }
    if (f->n == 0) {
        if (f->eof) return 0;
        e200_fs_err e = no_room(r);
        if (e == E200_FS_LOST) f->err = e;
        return -(long)e;
    }
    e200_sftp_req a;
    if (!take_oldest(r, f, &a, buf)) return -(long)E200_FS_AGAIN;
    if (a.err != E200_FS_OK) {
        f->err = a.err;
        return -(long)a.err;
    }
    if (a.end || a.len == 0) {
        f->eof = true;
        return 0;
    }
    return (long)a.len;
}

static e200_fs_err r_write(void *ctx, void *file, const void *buf, size_t n)
{
    e200_remote *r = ctx;
    rfile *f = file;
    if (f->err) return f->err;
    if (n > E200_SFTP_DATA_MAX) return E200_FS_IO;
    reap_orphans(r);
    e200_sftp_req a;
    while (f->n && take_oldest(r, f, &a, NULL))
        if (a.err != E200_FS_OK) {
            f->err = a.err;
            return a.err;
        }
    if (f->n >= AHEAD) return no_room(r);
    e200_sftp_req q;
    memset(&q, 0, sizeof q);
    q.op = E200_SFTP_WRITE;
    q.handle = f->handle;
    q.len = n;
    unsigned id = e200_ssh_sftp_send(r->ssh, &q, buf);
    if (!id) return no_room(r);
    f->ids[f->n++] = id;
    return E200_FS_OK; /* acknowledged later: an error shows at a later write or close */
}

static e200_fs_err r_close(void *ctx, void *file)
{
    e200_remote *r = ctx;
    rfile *f = file;
    f->closing = true;
    e200_fs_err err = close_step(r, f);
    if (err != E200_FS_AGAIN) file_unlink(r, f);
    return err;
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
        .mkdir = r_mkdir,
        .rmdir = r_rmdir,
        .remove = r_remove,
        .rename = r_rename,
        .replace = r_replace,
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
    while (r->files) file_unlink(r, r->files);
    listing_free(&r->win.cur);
    listing_free(&r->win.next);
    listing_free(&r->job.cur);
    listing_free(&r->job.next);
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

bool e200_remote_read(e200_remote *r, const char *dir)
{
    if (r->state != E200_REMOTE_READY) return false;
    return read_start(&r->win, dir);
}

bool e200_remote_reading(const e200_remote *r)
{
    return r->win.step != R_IDLE || r->win.wanted;
}

bool e200_remote_read_done(e200_remote *r, e200_fs_err *err, const char **dir)
{
    if (!r->win.done) return false;
    r->win.done = false;
    if (err) *err = r->win.done_err;
    if (dir) *dir = r->win.done_dir;
    return true;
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
        if (s == E200_REMOTE_FAILED) {
            read_lost(&r->win);
            read_lost(&r->job);
        }
        return changed;
    }
    if (r->state != E200_REMOTE_READY) {
        /* Logged in: learn the home directory first. */
        if (r->state != E200_REMOTE_CONNECTING) {
            r->state = E200_REMOTE_CONNECTING;
            changed = true;
        }
        if (!r->home_id) r->home_id = send_op(r, E200_SFTP_REALPATH, ".", 0, 0, NULL);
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
    reap_orphans(r);
    if (r->call_used && !r->call_sent) send_call(r); /* one that waited for room */
    files_tick(r);
    if (r->job.step != R_IDLE || r->job.wanted) read_some(r, &r->job);
    changed |= read_some(r, &r->win);
    return changed;
}

bool e200_remote_busy(const e200_remote *r)
{
    /* A call answered and not yet taken is the caller's to come back for. */
    if (r->call_used && !(r->call_sent && e200_ssh_sftp_answered(r->ssh, r->call_id))) return true;
    if (r->norphans || r->job.step != R_IDLE || r->job.wanted) return true;
    for (const rfile *f = r->files; f; f = f->next)
        if (f->closing && !f->closed) return true;
    return false;
}
