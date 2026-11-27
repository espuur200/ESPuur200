#define _POSIX_C_SOURCE 200809L /* localtime_r */
/* Notes on a server, edited through a copy on the card (step 19g). See
 * rnote.h. */
#include "e200/rnote.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/fsjob.h"
#include "e200/safefile.h"
#include "e200/vault.h"

#define BUDGET (32 * 1024)
#define HOST_MAX 64

/* ---- Paths ---------------------------------------------------------------- */

void e200_rnote_host_dir(const char *host, char *out, size_t cap)
{
    if (!cap) return;
    size_t n = 0;
    for (const char *s = host; *s && n + 1 < cap; s++) {
        char c = *s;
        if (strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20) c = '_';
        out[n++] = c;
    }
    if (n == 0 && cap > 1) out[n++] = '_';
    if (n == 1 && out[0] == '.') out[0] = '_';
    out[n] = '\0';
}

static bool base_dir(const char *root, char *out, size_t cap)
{
    return e200_path_join(out, cap, root, E200_RNOTE_DIR);
}

bool e200_rnote_copy_path(const char *root, const char *host, const char *rpath, char *out,
                          size_t cap)
{
    char base[E200_PATH_MAX], hd[HOST_MAX];
    if (!base_dir(root, base, sizeof base)) return false;
    e200_rnote_host_dir(host, hd, sizeof hd);
    while (*rpath == '/') rpath++;
    if (!*rpath) return false;
    int n = snprintf(out, cap, "%s/%s/%s", base, hd, rpath);
    return n > 0 && (size_t)n < cap;
}

bool e200_rnote_parse(const char *root, const char *path, char *host, size_t hcap, char *rpath,
                      size_t rcap)
{
    char base[E200_PATH_MAX];
    if (!base_dir(root, base, sizeof base)) return false;
    const char *in = e200_path_inside(base, path);
    if (!in) return false;
    while (*in == '/') in++;
    const char *slash = strchr(in, '/');
    if (!slash || slash == in || !slash[1]) return false;
    size_t hl = (size_t)(slash - in);
    if (host) {
        if (hl >= hcap) return false;
        memcpy(host, in, hl);
        host[hl] = '\0';
    }
    if (rpath) {
        int n = snprintf(rpath, rcap, "%s", slash);
        if (n < 0 || (size_t)n >= rcap) return false;
    }
    return true;
}

/* The state file of `copy`: DIR/.NAME.e200rn. */
static bool meta_path(const char *copy, char *out, size_t cap)
{
    const char *slash = strrchr(copy, '/');
    const char *name = slash ? slash + 1 : copy;
    int dl = slash ? (int)(slash - copy) : 0;
    int n = slash ? snprintf(out, cap, "%.*s/.%s" E200_RNOTE_META, dl, copy, name)
                  : snprintf(out, cap, ".%s" E200_RNOTE_META, name);
    return n > 0 && (size_t)n < cap;
}

bool e200_rnote_meta_read(const char *copy, e200_rnote_meta *m)
{
    char mp[E200_PATH_MAX];
    memset(m, 0, sizeof *m);
    if (!meta_path(copy, mp, sizeof mp)) return false;
    e200_safe_recover(mp);
    FILE *f = fopen(mp, "rb");
    if (!f) return false;
    char line[600];
    bool head = false, base = false;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        unsigned long long size;
        long long mtime;
        int u;
        if (strcmp(line, "esp200-rnote 1") == 0) {
            head = true;
        } else if (sscanf(line, "base %llu %lld", &size, &mtime) == 2) {
            m->size = size;
            m->mtime = mtime;
            base = true;
        } else if (sscanf(line, "unsent %d", &u) == 1) {
            m->unsent = u != 0;
        } else if (strncmp(line, "conflict ", 9) == 0) {
            const char *c = line + 9;
            snprintf(m->conflict, sizeof m->conflict, "%.511s", strcmp(c, "-") == 0 ? "" : c);
        }
    }
    fclose(f);
    return head && base;
}

bool e200_rnote_meta_write(const char *copy, const e200_rnote_meta *m)
{
    char mp[E200_PATH_MAX];
    if (!meta_path(copy, mp, sizeof mp)) return false;
    FILE *f = e200_safe_begin(mp);
    if (!f) return false;
    int n = fprintf(f, "esp200-rnote 1\nbase %" PRIu64 " %" PRId64 "\nunsent %d\nconflict %s\n",
                    m->size, m->mtime, m->unsent ? 1 : 0, m->conflict[0] ? m->conflict : "-");
    return e200_safe_finish(f, mp, n > 0);
}

void e200_rnote_conflict_path(const char *rpath, time_t when, char *out, size_t cap)
{
    struct tm tm;
    char stamp[32];
#if defined(_WIN32)
    localtime_s(&tm, &when);
#else
    localtime_r(&when, &tm);
#endif
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H%M", &tm);
    const char *slash = strrchr(rpath, '/');
    const char *name = slash ? slash + 1 : rpath;
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) dot = name + strlen(name);
    snprintf(out, cap, "%.*s (conflict %s)%s", (int)(dot - rpath), rpath, stamp, dot);
}

/* ---- The engine ------------------------------------------------------------ */

typedef enum { OP_NONE, OP_FETCH, OP_SEND } op_kind;

struct e200_rnote {
    char root[E200_PATH_MAX];
    char (*queue)[E200_PATH_MAX]; /* copies waiting to be sent */
    int nq;
    /* The last state looked up from the card, so that drawing does not
     * read the card. */
    char memo_path[E200_PATH_MAX];
    e200_rnote_state memo;
    bool memo_valid;
    char scan_host[HOST_MAX]; /* look for unsent copies of this host's */
    bool scan_due;
    bool stalled; /* a send failed: wait for the next connect */

    op_kind op;
    int phase;
    char host[HOST_MAX]; /* the host's folder name */
    char rpath[E200_PATH_MAX];
    char copy[E200_PATH_MAX];
    char target[E200_PATH_MAX];
    e200_rnote_meta meta;
    bool have_meta;
    e200_fs_info info;
    e200_fsjob *job;
    bool resend; /* saved again while being sent */
    time_t when; /* a new conflict copy's time, and its number */
    int tries;
    bool (*editing)(void *ctx, const char *path);
    void *editing_ctx;

    char ev_path[E200_PATH_MAX];
    char ev_text[E200_PATH_MAX];
};

e200_rnote *e200_rnote_new(const char *root)
{
    e200_rnote *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->queue = calloc(E200_RNOTE_QUEUE, sizeof *r->queue);
    if (!r->queue) {
        free(r);
        return NULL;
    }
    snprintf(r->root, sizeof r->root, "%s", root);
    return r;
}

static void stop_op(e200_rnote *r)
{
    if (r->job) {
        e200_fsjob_cancel(r->job);
        e200_fsjob_free(r->job);
        r->job = NULL;
    }
    r->op = OP_NONE;
    r->phase = 0;
}

void e200_rnote_free(e200_rnote *r)
{
    if (!r) return;
    stop_op(r);
    free(r->queue);
    free(r);
}

static int find_queued(const e200_rnote *r, const char *path)
{
    for (int i = 0; i < r->nq; i++)
        if (strcmp(r->queue[i], path) == 0) return i;
    return -1;
}

static void enqueue(e200_rnote *r, const char *path)
{
    if (find_queued(r, path) >= 0 || r->nq >= E200_RNOTE_QUEUE) return;
    snprintf(r->queue[r->nq++], E200_PATH_MAX, "%s", path);
}

static void dequeue(e200_rnote *r, const char *path)
{
    int i = find_queued(r, path);
    if (i < 0) return;
    memmove(r->queue[i], r->queue[i + 1], (size_t)(r->nq - i - 1) * sizeof r->queue[0]);
    r->nq--;
}

static void forget_memo(e200_rnote *r)
{
    r->memo_valid = false;
}

static bool same_host(const char *dir, const char *host)
{
    char hd[HOST_MAX];
    e200_rnote_host_dir(host, hd, sizeof hd);
    return strcmp(dir, hd) == 0;
}

void e200_rnote_set_editing(e200_rnote *r, bool (*fn)(void *ctx, const char *path), void *ctx)
{
    r->editing = fn;
    r->editing_ctx = ctx;
}

bool e200_rnote_fetch(e200_rnote *r, const char *host, const char *rpath)
{
    if (r->op != OP_NONE) return false;
    e200_rnote_host_dir(host, r->host, sizeof r->host);
    if (!e200_rnote_copy_path(r->root, host, rpath, r->copy, sizeof r->copy)) return false;
    snprintf(r->rpath, sizeof r->rpath, "%s", rpath);
    r->op = OP_FETCH;
    r->phase = 0;
    return true;
}

void e200_rnote_saved(e200_rnote *r, const char *path)
{
    if (!e200_rnote_parse(r->root, path, NULL, 0, NULL, 0)) return;
    e200_rnote_meta m;
    if (!e200_rnote_meta_read(path, &m)) return; /* not fetched by us: no base to compare */
    if (!m.unsent) {
        m.unsent = true;
        e200_rnote_meta_write(path, &m);
    }
    forget_memo(r);
    enqueue(r, path);
    r->stalled = false;
    if (r->op == OP_SEND && strcmp(r->copy, path) == 0) r->resend = true;
}

e200_rnote_state e200_rnote_state_of(e200_rnote *r, const char *path)
{
    if (find_queued(r, path) >= 0) return E200_RNOTE_UNSENT;
    if (r->memo_valid && strcmp(r->memo_path, path) == 0) return r->memo;
    e200_rnote_state st = E200_RNOTE_NOT;
    e200_rnote_meta m;
    if (e200_rnote_parse(r->root, path, NULL, 0, NULL, 0) && e200_rnote_meta_read(path, &m)) {
        st = m.unsent ? E200_RNOTE_UNSENT : m.conflict[0] ? E200_RNOTE_CONFLICT : E200_RNOTE_SENT;
        if (m.unsent) enqueue(r, path);
    }
    snprintf(r->memo_path, sizeof r->memo_path, "%s", path);
    r->memo = st;
    r->memo_valid = true;
    return st;
}

bool e200_rnote_queued(const e200_rnote *r, const char *path)
{
    return find_queued(r, path) >= 0;
}

void e200_rnote_connected(e200_rnote *r, const char *host)
{
    e200_rnote_host_dir(host, r->scan_host, sizeof r->scan_host);
    r->scan_due = true;
    r->stalled = false;
}

void e200_rnote_disconnected(e200_rnote *r)
{
    stop_op(r);
    r->scan_due = false;
}

bool e200_rnote_busy(const e200_rnote *r)
{
    return r->op != OP_NONE;
}

bool e200_rnote_waiting(e200_rnote *r, const char *host)
{
    if (r->scan_due) return true;
    if (r->stalled) return false;
    char hd[HOST_MAX];
    for (int i = 0; i < r->nq; i++)
        if (e200_rnote_parse(r->root, r->queue[i], hd, sizeof hd, NULL, 0) && same_host(hd, host))
            return true;
    return false;
}

/* ---- Looking for unsent copies ---- */

typedef struct {
    e200_rnote *r;
    const char *dir;
    int depth;
} scan_ctx;

static void scan_dir(e200_rnote *r, const char *dir, int depth);

static bool scan_entry(void *arg, const char *name, const e200_fs_info *info)
{
    scan_ctx *c = arg;
    char full[E200_PATH_MAX];
    if (!e200_path_join(full, sizeof full, c->dir, name)) return true;
    if (info->kind == E200_FS_DIR) {
        if (name[0] != '.') scan_dir(c->r, full, c->depth + 1);
        return true;
    }
    size_t n = strlen(name), s = strlen(E200_RNOTE_META);
    if (name[0] != '.' || n <= s + 1 || strcmp(name + n - s, E200_RNOTE_META) != 0) return true;
    /* ".NAME.e200rn" is the state of NAME. */
    char copy[E200_PATH_MAX];
    int k = snprintf(copy, sizeof copy, "%s/%.*s", c->dir, (int)(n - s - 1), name + 1);
    if (k <= 0 || (size_t)k >= sizeof copy) return true;
    e200_rnote_meta m;
    if (e200_rnote_meta_read(copy, &m) && m.unsent) enqueue(c->r, copy);
    return true;
}

static void scan_dir(e200_rnote *r, const char *dir, int depth)
{
    if (depth > 24) return;
    scan_ctx c = {r, dir, depth};
    e200_fs_local.list(e200_fs_local.ctx, dir, scan_entry, &c);
}

/* ---- Opening ---- */

static e200_rnote_event event(e200_rnote *r, e200_rnote_event ev, const char *path,
                              const char *text, const char **opath, const char **otext)
{
    snprintf(r->ev_path, sizeof r->ev_path, "%s", path ? path : "");
    snprintf(r->ev_text, sizeof r->ev_text, "%s", text ? text : "");
    if (opath) *opath = r->ev_path;
    if (otext) *otext = r->ev_text;
    return ev;
}

static bool file_exists(const char *path)
{
    e200_fs_info info;
    return e200_fs_local.stat(e200_fs_local.ctx, path, &info) == E200_FS_OK &&
           info.kind == E200_FS_FILE;
}

/* Start copying `from` on `src` to the full path `to` on `dst`, replacing
 * what is there. */
static bool start_copy(e200_rnote *r, const e200_fs *src, const e200_fs *dst, const char *from,
                       const char *to)
{
    const char *sources[1] = {from};
    r->job = e200_fsjob_new(E200_FSJOB_COPY, src, dst, sources, 1, to, true);
    if (!r->job) return false;
    e200_fsjob_options(r->job, false, true);
    return true;
}

/* Step the copy: 1 done, 0 not yet, -1 failed (with the reason in ev_text). */
static int step_copy(e200_rnote *r)
{
    e200_fsjob_state st = e200_fsjob_state_of(r->job);
    for (int i = 0; i < 64 && (st == E200_FSJOB_SCANNING || st == E200_FSJOB_RUNNING); i++) {
        st = e200_fsjob_step(r->job, BUDGET);
        if (e200_fsjob_waiting(r->job)) break;
    }
    if (st == E200_FSJOB_SCANNING || st == E200_FSJOB_RUNNING) return 0;
    int rc = st == E200_FSJOB_DONE ? 1 : -1;
    if (rc < 0) {
        const char *text = NULL;
        e200_fs_err err = st == E200_FSJOB_FAILED ? e200_fsjob_error(r->job, NULL, &text)
                                                  : E200_FS_IO;
        snprintf(r->ev_text, sizeof r->ev_text, "%s", text && *text ? text : e200_fs_err_text(err));
    }
    e200_fsjob_free(r->job);
    r->job = NULL;
    return rc;
}

static e200_rnote_event fetch_tick(e200_rnote *r, const e200_fs *rfs, const char **path,
                                   const char **text)
{
    switch (r->phase) {
    case 0:
        r->have_meta = e200_rnote_meta_read(r->copy, &r->meta) && file_exists(r->copy);
        if (r->have_meta && (r->meta.unsent || (r->editing && r->editing(r->editing_ctx, r->copy)))) {
            /* Changes not on the server yet, saved or still in the editor:
             * they are the note to edit, and are sent against the base
             * they were made on. */
            if (r->meta.unsent) enqueue(r, r->copy);
            stop_op(r);
            return event(r, E200_RNOTE_EV_OPEN, r->copy, NULL, path, text);
        }
        r->phase = 1;
        /* fall through */
    case 1: {
        e200_fs_err err = rfs->stat(rfs->ctx, r->rpath, &r->info);
        if (err == E200_FS_AGAIN) return E200_RNOTE_EV_NONE;
        if (err == E200_FS_OK && r->info.kind != E200_FS_FILE) err = E200_FS_BAD_NAME;
        if (err != E200_FS_OK) {
            stop_op(r);
            return event(r, E200_RNOTE_EV_FAILED, r->rpath, e200_fs_err_text(err), path, text);
        }
        if (r->have_meta && !r->meta.conflict[0] && r->meta.size == r->info.size &&
            r->meta.mtime == r->info.mtime) {
            stop_op(r);
            return event(r, E200_RNOTE_EV_OPEN, r->copy, NULL, path, text);
        }
        char dir[E200_PATH_MAX];
        e200_path_dir(r->copy, dir, sizeof dir);
        e200_fs_err derr = e200_fs_make_dirs(&e200_fs_local, dir);
        if (derr != E200_FS_OK || !start_copy(r, rfs, &e200_fs_local, r->rpath, r->copy)) {
            stop_op(r);
            return event(r, E200_RNOTE_EV_FAILED, r->rpath,
                         e200_fs_err_text(derr != E200_FS_OK ? derr : E200_FS_NO_MEMORY), path,
                         text);
        }
        r->phase = 2;
        return E200_RNOTE_EV_NONE;
    }
    default: {
        int rc = step_copy(r);
        if (rc == 0) return E200_RNOTE_EV_NONE;
        if (rc < 0) {
            char why[E200_PATH_MAX];
            snprintf(why, sizeof why, "%s", r->ev_text);
            stop_op(r);
            return event(r, E200_RNOTE_EV_FAILED, r->rpath, why, path, text);
        }
        e200_rnote_meta m = {0};
        m.size = r->info.size;
        m.mtime = r->info.mtime;
        e200_rnote_meta_write(r->copy, &m);
        forget_memo(r);
        dequeue(r, r->copy);
        stop_op(r);
        return event(r, E200_RNOTE_EV_OPEN, r->copy, NULL, path, text);
    }
    }
}

/* ---- Sending ---- */

static e200_rnote_event send_failed(e200_rnote *r)
{
    /* Stays unsent; tried again after the next connect or save. */
    r->stalled = true;
    stop_op(r);
    return E200_RNOTE_EV_NONE;
}

static e200_rnote_event send_tick(e200_rnote *r, const e200_fs *rfs, const char **path,
                                  const char **text)
{
    switch (r->phase) {
    case 0:
        if (!e200_rnote_meta_read(r->copy, &r->meta) || !file_exists(r->copy)) {
            dequeue(r, r->copy); /* nothing to send it against */
            stop_op(r);
            return E200_RNOTE_EV_NONE;
        }
        r->phase = 1;
        /* fall through */
    case 1: {
        e200_fs_err err = rfs->stat(rfs->ctx, r->rpath, &r->info);
        if (err == E200_FS_AGAIN) return E200_RNOTE_EV_NONE;
        bool changed;
        if (err == E200_FS_OK)
            changed = r->info.kind != E200_FS_FILE || r->info.size != r->meta.size ||
                      r->info.mtime != r->meta.mtime;
        else if (err == E200_FS_MISSING)
            changed = true;
        else
            return send_failed(r);
        r->resend = false;
        if (r->meta.conflict[0] || !changed) {
            snprintf(r->target, sizeof r->target, "%s", r->meta.conflict[0] ? r->meta.conflict
                                                                             : r->rpath);
            if (!start_copy(r, &e200_fs_local, rfs, r->copy, r->target)) return send_failed(r);
            r->phase = 2;
            return E200_RNOTE_EV_NONE;
        }
        /* A new copy beside the note: a name nothing has yet. */
        r->when = time(NULL);
        r->tries = 1;
        e200_rnote_conflict_path(r->rpath, r->when, r->target, sizeof r->target);
        r->phase = 4;
        return E200_RNOTE_EV_NONE;
    }
    case 4: {
        e200_fs_info info;
        e200_fs_err err = rfs->stat(rfs->ctx, r->target, &info);
        if (err == E200_FS_AGAIN) return E200_RNOTE_EV_NONE;
        if (err == E200_FS_OK) {
            if (++r->tries > 99) return send_failed(r);
            char base[E200_PATH_MAX];
            e200_rnote_conflict_path(r->rpath, r->when, base, sizeof base);
            /* "a (conflict ...).md" -> "a (conflict ... 2).md" */
            char *close = strrchr(base, ')');
            if (!close) return send_failed(r);
            snprintf(r->target, sizeof r->target, "%.*s %d%s", (int)(close - base), base, r->tries,
                     close);
            return E200_RNOTE_EV_NONE;
        }
        if (err != E200_FS_MISSING) return send_failed(r);
        if (!start_copy(r, &e200_fs_local, rfs, r->copy, r->target)) return send_failed(r);
        r->phase = 2;
        return E200_RNOTE_EV_NONE;
    }
    case 2: {
        int rc = step_copy(r);
        if (rc == 0) return E200_RNOTE_EV_NONE;
        if (rc < 0) return send_failed(r);
        if (strcmp(r->target, r->rpath) != 0) {
            /* Beside the note: the base stays the server's note. */
            snprintf(r->meta.conflict, sizeof r->meta.conflict, "%s", r->target);
            r->meta.unsent = r->resend;
            e200_rnote_meta_write(r->copy, &r->meta);
            forget_memo(r);
            if (!r->resend) dequeue(r, r->copy);
            const char *slash = strrchr(r->target, '/');
            char copy[E200_PATH_MAX];
            snprintf(copy, sizeof copy, "%s", r->copy);
            char name[E200_PATH_MAX];
            snprintf(name, sizeof name, "%s", slash ? slash + 1 : r->target);
            stop_op(r);
            return event(r, E200_RNOTE_EV_CONFLICT, copy, name, path, text);
        }
        r->phase = 3;
    }
        /* fall through */
    default: {
        e200_fs_err err = rfs->stat(rfs->ctx, r->rpath, &r->info);
        if (err == E200_FS_AGAIN) return E200_RNOTE_EV_NONE;
        if (err != E200_FS_OK) return send_failed(r);
        r->meta.size = r->info.size;
        r->meta.mtime = r->info.mtime;
        r->meta.unsent = r->resend;
        e200_rnote_meta_write(r->copy, &r->meta);
        forget_memo(r);
        if (!r->resend) dequeue(r, r->copy);
        char copy[E200_PATH_MAX];
        snprintf(copy, sizeof copy, "%s", r->copy);
        stop_op(r);
        return event(r, E200_RNOTE_EV_SENT, copy, NULL, path, text);
    }
    }
}

e200_rnote_event e200_rnote_tick(e200_rnote *r, const e200_fs *rfs, const char *host,
                                 const char **path, const char **text)
{
    if (!rfs) {
        if (r->op == OP_SEND) stop_op(r); /* stays queued */
        if (r->op == OP_FETCH) {
            stop_op(r);
            return event(r, E200_RNOTE_EV_FAILED, r->rpath, "Not connected", path, text);
        }
        return E200_RNOTE_EV_NONE;
    }
    if (r->op == OP_FETCH) return fetch_tick(r, rfs, path, text);
    if (r->op == OP_SEND) return send_tick(r, rfs, path, text);
    if (r->scan_due) {
        r->scan_due = false;
        char dir[E200_PATH_MAX], base[E200_PATH_MAX];
        if (base_dir(r->root, base, sizeof base) &&
            e200_path_join(dir, sizeof dir, base, r->scan_host))
            scan_dir(r, dir, 0);
        forget_memo(r);
    }
    if (r->stalled) return E200_RNOTE_EV_NONE;
    char hd[HOST_MAX], rp[E200_PATH_MAX];
    for (int i = 0; i < r->nq; i++) {
        if (!e200_rnote_parse(r->root, r->queue[i], hd, sizeof hd, rp, sizeof rp) ||
            !same_host(hd, host))
            continue;
        snprintf(r->copy, sizeof r->copy, "%s", r->queue[i]);
        snprintf(r->rpath, sizeof r->rpath, "%s", rp);
        snprintf(r->host, sizeof r->host, "%s", hd);
        r->op = OP_SEND;
        r->phase = 0;
        return send_tick(r, rfs, path, text);
    }
    return E200_RNOTE_EV_NONE;
}
