#define _POSIX_C_SOURCE 200809L /* strdup */
/* Filer's jobs (fsjob.h). */
#include "e200/fsjob.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/filer.h"
#include "e200/vault.h"

#define UNIT 4096 /* what a step other than copying counts for */

typedef enum { OP_MKDIR, OP_COPY, OP_REMOVE, OP_RMDIR, OP_RENAME } op_kind;

typedef struct {
    op_kind op;
    bool move;      /* COPY: remove the source once copied; RMDIR: only if empty */
    size_t src, dst; /* offsets in the pool, or (size_t)-1 */
    uint64_t size;
} step;

typedef struct {
    size_t src, dst; /* offsets in the pool */
    bool move;
} pending_dir;

struct e200_fsjob {
    e200_fsjob_kind kind;
    const e200_fs *src, *dst;
    e200_fsjob_state state;

    char *pool;
    size_t pool_len, pool_cap;
    step *steps;
    size_t nsteps, cap_steps;
    pending_dir *queue; /* directories still to list */
    size_t qhead, qlen, qcap;
    size_t *rmdirs; /* directories to remove at the end, in the order found */
    size_t nrm, cap_rm;
    bool rm_move;

    /* The sources, before the first slice. */
    char **sources;
    size_t nsources;
    char target[E200_PATH_MAX];
    bool as_name;
    bool make_target;  /* Backup: make the target directory if it is not there */
    int plan_phase;    /* 0 the target, 1 the sources, 2 the directories */
    size_t src_i;      /* the source being planned */
    bool src_known;    /* its stat is in src_info */
    e200_fs_info src_info;
    size_t target_part; /* making the target: the prefix being made */

    size_t cur; /* the step being carried out */
    int ph;     /* how far into it (a copy's phases) */
    void *in, *out;
    bool tmp_made; /* the temporary file is there, not yet in place */
    char tmp[E200_PATH_MAX];
    char *buf;
    size_t have;      /* bytes read into buf, not yet written */
    int64_t mtime;    /* the source's, for the copy */
    bool waiting;     /* the last call said AGAIN: nothing more this slice */
    bool replace_all;
    bool skip_unchanged;
    size_t unchanged;
    bool answered; /* the question about the current step was answered yes */
    size_t skipped;

    e200_fsjob_progress prog;
    char name[E200_PATH_MAX]; /* shown in the progress box */
    e200_fs_err err;
    char err_name[E200_PATH_MAX];
    const char *err_text;
};

#define NONE ((size_t)-1)

static const char *at(const e200_fsjob *j, size_t off)
{
    return off == NONE ? "" : j->pool + off;
}

static size_t put(e200_fsjob *j, const char *s)
{
    size_t n = strlen(s) + 1;
    if (j->pool_len + n > j->pool_cap) {
        size_t cap = j->pool_cap ? j->pool_cap : 4096;
        while (j->pool_len + n > cap) cap *= 2;
        char *p = realloc(j->pool, cap);
        if (!p) return NONE;
        j->pool = p;
        j->pool_cap = cap;
    }
    memcpy(j->pool + j->pool_len, s, n);
    size_t off = j->pool_len;
    j->pool_len += n;
    return off;
}

static const char *base_of(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

static void set_name(e200_fsjob *j, const char *path)
{
    snprintf(j->name, sizeof j->name, "%s", base_of(path));
    j->prog.name = j->name;
}

static void fail(e200_fsjob *j, e200_fs_err err, const char *path, const char *text)
{
    j->state = E200_FSJOB_FAILED;
    j->err = err;
    j->err_text = text ? text : e200_fs_err_text(err);
    snprintf(j->err_name, sizeof j->err_name, "%s", path ? base_of(path) : "");
}

static bool add_step(e200_fsjob *j, op_kind op, bool move, size_t src, size_t dst, uint64_t size)
{
    if (src == NONE && op != OP_MKDIR) goto nomem;
    if (j->nsteps >= E200_FSJOB_MAX_STEPS) {
        fail(j, E200_FS_NO_MEMORY, NULL, "Too many files");
        return false;
    }
    if (j->nsteps == j->cap_steps) {
        size_t cap = j->cap_steps ? j->cap_steps * 2 : 64;
        step *s = realloc(j->steps, cap * sizeof *s);
        if (!s) goto nomem;
        j->steps = s;
        j->cap_steps = cap;
    }
    j->steps[j->nsteps++] = (step){op, move, src, dst, size};
    if (op == OP_COPY) {
        j->prog.files_total++;
        j->prog.bytes_total += size;
    } else if (op == OP_REMOVE || op == OP_RENAME) {
        j->prog.files_total++;
    }
    return true;
nomem:
    fail(j, E200_FS_NO_MEMORY, NULL, NULL);
    return false;
}

static bool enqueue(e200_fsjob *j, size_t src, size_t dst, bool move)
{
    if (src == NONE) goto nomem;
    if (j->qlen == j->qcap) {
        size_t cap = j->qcap ? j->qcap * 2 : 16;
        pending_dir *q = realloc(j->queue, cap * sizeof *q);
        if (!q) goto nomem;
        j->queue = q;
        j->qcap = cap;
    }
    j->queue[j->qlen++] = (pending_dir){src, dst, move};
    return true;
nomem:
    fail(j, E200_FS_NO_MEMORY, NULL, NULL);
    return false;
}

static bool remember_rmdir(e200_fsjob *j, size_t src)
{
    if (j->nrm == j->cap_rm) {
        size_t cap = j->cap_rm ? j->cap_rm * 2 : 16;
        size_t *r = realloc(j->rmdirs, cap * sizeof *r);
        if (!r) {
            fail(j, E200_FS_NO_MEMORY, NULL, NULL);
            return false;
        }
        j->rmdirs = r;
        j->cap_rm = cap;
    }
    j->rmdirs[j->nrm++] = src;
    return true;
}

e200_fsjob *e200_fsjob_new(e200_fsjob_kind kind, const e200_fs *src, const e200_fs *dst,
                           const char *const *sources, size_t count, const char *target,
                           bool as_name)
{
    e200_fsjob *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    j->kind = kind;
    j->src = src;
    j->dst = dst ? dst : src;
    j->state = E200_FSJOB_SCANNING;
    j->prog.name = "";
    j->sources = calloc(count ? count : 1, sizeof *j->sources);
    j->buf = kind == E200_FSJOB_DELETE ? NULL : malloc(E200_FSJOB_BLOCK);
    if (!j->sources || (kind != E200_FSJOB_DELETE && !j->buf)) {
        e200_fsjob_free(j);
        return NULL;
    }
    for (size_t i = 0; i < count; i++) {
        j->sources[i] = strdup(sources[i]);
        if (!j->sources[i]) {
            j->nsources = i;
            e200_fsjob_free(j);
            return NULL;
        }
    }
    j->nsources = count;
    snprintf(j->target, sizeof j->target, "%s", target ? target : "");
    j->as_name = as_name && count == 1;
    return j;
}

/* Close what is open and, if asked, remove the temporary file. A back
 * end on the network finishes these by itself (fs.h), so they are called
 * once, whatever they answer. */
static void close_files(e200_fsjob *j, bool remove_tmp)
{
    if (j->in) j->src->close(j->src->ctx, j->in);
    if (j->out) j->dst->close(j->dst->ctx, j->out);
    if (j->tmp_made && remove_tmp) j->dst->remove(j->dst->ctx, j->tmp);
    if (remove_tmp) j->tmp_made = false;
    j->in = j->out = NULL;
    j->have = 0;
}

void e200_fsjob_free(e200_fsjob *j)
{
    if (!j) return;
    close_files(j, true);
    for (size_t i = 0; i < j->nsources; i++) free(j->sources[i]);
    free(j->sources);
    free(j->pool);
    free(j->steps);
    free(j->queue);
    free(j->rmdirs);
    free(j->buf);
    free(j);
}

/* ---- Making the plan ------------------------------------------------------- *
 *
 * Every call may answer AGAIN on the server (fs.h): the job then stops
 * for this slice with nothing changed, and the next slice makes the same
 * call again. So each part of the work keeps how far it has got. */

/* A call said AGAIN: wait for the next slice. Returns true for it. */
static bool again(e200_fsjob *j, e200_fs_err err)
{
    if (err != E200_FS_AGAIN) return false;
    j->waiting = true;
    return true;
}

static bool inside(const char *dir, const char *path)
{
    size_t n = strlen(dir);
    return strncmp(dir, path, n) == 0 && path[n] == '/';
}

/* The target first: a directory there, or made (Backup), or the job
 * fails. With as_name the target is the new name itself. */
static void plan_target(e200_fsjob *j)
{
    if (j->kind == E200_FSJOB_DELETE || j->as_name || !j->target[0]) {
        j->plan_phase = 1;
        return;
    }
    e200_fs_info info;
    e200_fs_err err = j->dst->stat(j->dst->ctx, j->target, &info);
    if (again(j, err)) return;
    if (err == E200_FS_OK && info.kind != E200_FS_DIR) {
        fail(j, E200_FS_EXISTS, j->target, "Not a directory");
        return;
    }
    if (err == E200_FS_MISSING && j->make_target) {
        /* Each directory down to the target, made if it is not there. */
        char p[E200_PATH_MAX];
        snprintf(p, sizeof p, "%s", j->target);
        for (size_t i = 1, n = strlen(p); i <= n; i++) {
            if (p[i] != '/' && p[i] != '\0') continue;
            char c = p[i];
            p[i] = '\0';
            if (!add_step(j, OP_MKDIR, false, NONE, put(j, p), 0)) return;
            p[i] = c;
        }
    } else if (err != E200_FS_OK) {
        fail(j, err, j->target, NULL);
        return;
    }
    j->plan_phase = 1;
}

/* The sources, one a call: what each one becomes. */
static void plan_source(e200_fsjob *j)
{
    if (j->src_i >= j->nsources) {
        j->plan_phase = 2;
        return;
    }
    const char *s = j->sources[j->src_i];
    if (!j->src_known) {
        e200_fs_err err = j->src->stat(j->src->ctx, s, &j->src_info);
        if (again(j, err)) return;
        if (err != E200_FS_OK) {
            fail(j, err, s, NULL);
            return;
        }
        j->src_known = true;
    }
    const e200_fs_info info = j->src_info;
    bool dir = info.kind == E200_FS_DIR;
    if (j->kind == E200_FSJOB_DELETE) {
        size_t so = put(j, s);
        if (dir && !info.link) {
            if (!enqueue(j, so, NONE, false) || !remember_rmdir(j, so)) return;
        } else {
            add_step(j, OP_REMOVE, false, so, NONE, info.size); /* a link: the link alone */
        }
        j->src_i++;
        j->src_known = false;
        return;
    }
    if (info.link) {
        fail(j, E200_FS_BAD_NAME, s, "Links are not copied");
        return;
    }
    char d[E200_PATH_MAX];
    if (j->as_name) {
        snprintf(d, sizeof d, "%s", j->target);
    } else if (!e200_path_join(d, sizeof d, j->target, base_of(s))) {
        fail(j, E200_FS_BAD_NAME, s, NULL);
        return;
    }
    bool same_fs = j->src == j->dst;
    if (same_fs && strcmp(s, d) == 0) {
        if (j->kind == E200_FSJOB_MOVE) { /* already there */
            j->src_i++;
            j->src_known = false;
            return;
        }
        fail(j, E200_FS_EXISTS, s, "Cannot copy a file onto itself");
        return;
    }
    if (same_fs && dir && inside(s, d)) {
        fail(j, E200_FS_BAD_NAME, s, "Cannot copy a directory into itself");
        return;
    }
    bool move = j->kind == E200_FSJOB_MOVE;
    if (move && same_fs) {
        e200_fs_info there;
        e200_fs_err err = j->dst->stat(j->dst->ctx, d, &there);
        if (again(j, err)) return;
        if (err == E200_FS_MISSING) {
            add_step(j, OP_RENAME, false, put(j, s), put(j, d), info.size);
            j->src_i++;
            j->src_known = false;
            return;
        }
    }
    size_t so = put(j, s), dof = put(j, d);
    if (dof == NONE) {
        fail(j, E200_FS_NO_MEMORY, NULL, NULL);
        return;
    }
    if (dir) {
        if (!add_step(j, OP_MKDIR, false, NONE, dof, 0) || !enqueue(j, so, dof, move)) return;
        if (move && !remember_rmdir(j, so)) return;
    } else {
        add_step(j, OP_COPY, move, so, dof, info.size);
    }
    j->src_i++;
    j->src_known = false;
}

typedef struct {
    e200_fsjob *j;
    pending_dir d;
    e200_fs_err err;
} scan_ctx;

static bool on_scan(void *arg, const char *name, const e200_fs_info *info)
{
    scan_ctx *c = arg;
    e200_fsjob *j = c->j;
    char s[E200_PATH_MAX], d[E200_PATH_MAX];
    if (!e200_path_join(s, sizeof s, at(j, c->d.src), name) ||
        (c->d.dst != NONE && !e200_path_join(d, sizeof d, at(j, c->d.dst), name))) {
        c->err = E200_FS_BAD_NAME;
        set_name(j, name);
        return false;
    }
    if (info->link) {
        /* Never gone through: Delete takes the link itself, Copy leaves it. */
        if (j->kind == E200_FSJOB_DELETE) return add_step(j, OP_REMOVE, false, put(j, s), NONE, 0);
        return true;
    }
    if (info->kind != E200_FS_DIR && info->kind != E200_FS_FILE) return true;
    /* Another copy's temporary file is never copied. */
    size_t nl = strlen(name), pl = strlen(E200_FILER_PART);
    if (name[0] == '.' && nl > pl && strcmp(name + nl - pl, E200_FILER_PART) == 0) return true;
    bool dir = info->kind == E200_FS_DIR;
    size_t so = put(j, s);
    if (j->kind == E200_FSJOB_DELETE) {
        if (dir) return enqueue(j, so, NONE, false) && remember_rmdir(j, so);
        return add_step(j, OP_REMOVE, false, so, NONE, info->size);
    }
    size_t dof = put(j, d);
    if (dof == NONE) {
        fail(j, E200_FS_NO_MEMORY, NULL, NULL);
        return false;
    }
    if (dir) {
        if (!add_step(j, OP_MKDIR, false, NONE, dof, 0)) return false;
        if (!enqueue(j, so, dof, c->d.move)) return false;
        return !c->d.move || remember_rmdir(j, so);
    }
    return add_step(j, OP_COPY, c->d.move, so, dof, info->size);
}

/* One directory listed; it leaves the queue only once read. */
static void scan_one(e200_fsjob *j)
{
    scan_ctx c = {j, j->queue[j->qhead], E200_FS_OK};
    set_name(j, at(j, c.d.src));
    /* A copy of the entry: the queue may move while it grows. */
    e200_fs_err err = j->src->list(j->src->ctx, at(j, c.d.src), on_scan, &c);
    if (again(j, err)) return;
    j->qhead++;
    if (j->state != E200_FSJOB_SCANNING) return;
    if (err == E200_FS_OK) err = c.err;
    if (err != E200_FS_OK) fail(j, err, at(j, c.d.src), NULL);
}

/* The plan is made: the directories to remove, deepest first; then the
 * room on the target. */
static void plan_done(e200_fsjob *j)
{
    for (size_t k = j->nrm; k-- > 0;)
        if (!add_step(j, OP_RMDIR, j->kind == E200_FSJOB_MOVE, j->rmdirs[k], NONE, 0)) return;
    j->prog.files_total = 0;
    for (size_t i = 0; i < j->nsteps; i++)
        if (j->steps[i].op == OP_COPY || j->steps[i].op == OP_REMOVE ||
            j->steps[i].op == OP_RENAME)
            j->prog.files_total++;
    if (j->prog.bytes_total && j->dst->free_space) {
        char dir[E200_PATH_MAX];
        uint64_t room;
        if (j->as_name)
            e200_path_dir(j->target, dir, sizeof dir);
        else
            snprintf(dir, sizeof dir, "%s", j->target);
        if (j->dst->free_space(j->dst->ctx, dir, &room) && room < j->prog.bytes_total) {
            fail(j, E200_FS_FULL, NULL, NULL);
            return;
        }
    }
    j->state = E200_FSJOB_RUNNING;
    j->cur = 0;
    j->ph = 0;
}

/* ---- Carrying it out -------------------------------------------------------- */

static void next(e200_fsjob *j)
{
    j->cur++;
    j->ph = 0;
    j->answered = false;
}

/* A copy's phases, one call each. */
enum {
    C_STAT_DST,  /* is something at the target? */
    C_STAT_SRC,  /* Backup's Modified files only: is it unchanged? */
    C_ASK,       /* Replace? */
    C_OPEN_IN,
    C_OPEN_OUT,  /* the temporary file */
    C_DATA,
    C_CLOSE_IN,
    C_CLOSE_OUT,
    C_TIME,      /* the source's time */
    C_SET_TIME,
    C_REPLACE,   /* the temporary file in place */
    C_REMOVE_SRC /* Move */
};

/* The copy failed after the temporary file was made: away with it. */
static void copy_failed(e200_fsjob *j, e200_fs_err err, const char *path)
{
    close_files(j, true);
    fail(j, err, path, NULL);
}

/* Some of the current copy; returns the work done (0 when it waits). */
static size_t copy_some(e200_fsjob *j, const step *st, size_t budget)
{
    const char *s = at(j, st->src), *d = at(j, st->dst);
    e200_fs_err err;
    e200_fs_info info;
    size_t done = 0;
    for (;;) {
        switch (j->ph) {
        case C_STAT_DST:
            set_name(j, s);
            err = j->dst->stat(j->dst->ctx, d, &info);
            if (again(j, err)) return done;
            if (err == E200_FS_MISSING) {
                j->ph = C_OPEN_IN;
            } else if (err != E200_FS_OK) {
                fail(j, err, d, NULL);
                return done;
            } else if (info.kind == E200_FS_DIR) {
                fail(j, E200_FS_EXISTS, d, "A directory has that name");
                return done;
            } else {
                j->src_info = info; /* what is there, for the comparison */
                j->ph = j->skip_unchanged ? C_STAT_SRC : C_ASK;
            }
            break;
        case C_STAT_SRC: {
            e200_fs_info si;
            err = j->src->stat(j->src->ctx, s, &si);
            if (again(j, err)) return done;
            if (err == E200_FS_OK && si.size == j->src_info.size &&
                j->src_info.mtime >= si.mtime - 2) {
                j->unchanged++;
                j->prog.files_done++;
                j->prog.bytes_done += st->size;
                next(j);
                return done + UNIT;
            }
            j->ph = C_ASK;
            break;
        }
        case C_ASK:
            if (!j->replace_all && !j->answered) {
                j->state = E200_FSJOB_ASK_REPLACE;
                return done;
            }
            j->ph = C_OPEN_IN;
            break;
        case C_OPEN_IN: {
            char dir[E200_PATH_MAX];
            e200_path_dir(d, dir, sizeof dir);
            int n = snprintf(j->tmp, sizeof j->tmp, "%s/.%s" E200_FILER_PART, dir, base_of(d));
            if (n < 0 || (size_t)n >= sizeof j->tmp) {
                fail(j, E200_FS_BAD_NAME, d, NULL);
                return done;
            }
            j->in = j->src->open(j->src->ctx, s, false, &err);
            if (!j->in && again(j, err)) return done;
            if (!j->in) {
                fail(j, err, s, NULL);
                return done;
            }
            j->ph = C_OPEN_OUT;
            break;
        }
        case C_OPEN_OUT:
            /* The file may be made before the answer comes (or without
             * one): from here it is removed if the copy does not finish. */
            j->tmp_made = true;
            j->out = j->dst->open(j->dst->ctx, j->tmp, true, &err);
            if (!j->out && again(j, err)) return done;
            if (!j->out) {
                close_files(j, true);
                fail(j, err, d, NULL);
                return done;
            }
            j->have = 0;
            j->ph = C_DATA;
            break;
        case C_DATA:
            while (done < budget) {
                if (j->have == 0) {
                    long n = j->src->read(j->src->ctx, j->in, j->buf, E200_FSJOB_BLOCK);
                    if (n == -(long)E200_FS_AGAIN) {
                        j->waiting = true;
                        return done;
                    }
                    if (n < 0) {
                        copy_failed(j, (e200_fs_err)-n, s);
                        return done;
                    }
                    if (n == 0) break; /* the end */
                    j->have = (size_t)n;
                }
                err = j->dst->write(j->dst->ctx, j->out, j->buf, j->have);
                if (again(j, err)) return done;
                if (err != E200_FS_OK) {
                    copy_failed(j, err, d);
                    return done;
                }
                done += j->have;
                j->prog.bytes_done += j->have;
                j->have = 0;
            }
            if (done >= budget) return done;
            j->ph = C_CLOSE_IN;
            break;
        case C_CLOSE_IN:
            err = j->src->close(j->src->ctx, j->in);
            if (again(j, err)) return done;
            j->in = NULL;
            j->ph = C_CLOSE_OUT;
            break;
        case C_CLOSE_OUT:
            err = j->dst->close(j->dst->ctx, j->out);
            if (again(j, err)) return done;
            j->out = NULL;
            if (err != E200_FS_OK) {
                copy_failed(j, err, d);
                return done;
            }
            j->ph = C_TIME;
            break;
        case C_TIME: {
            e200_fs_info si;
            err = j->src->stat(j->src->ctx, s, &si);
            if (again(j, err)) return done;
            j->mtime = si.mtime;
            j->ph = err == E200_FS_OK ? C_SET_TIME : C_REPLACE;
            break;
        }
        case C_SET_TIME:
            err = j->dst->set_mtime(j->dst->ctx, j->tmp, j->mtime);
            if (again(j, err)) return done;
            j->ph = C_REPLACE;
            break;
        case C_REPLACE:
            err = j->dst->replace(j->dst->ctx, j->tmp, d);
            if (again(j, err)) return done;
            if (err != E200_FS_OK) {
                copy_failed(j, err, d);
                return done;
            }
            j->tmp_made = false;
            if (!st->move) {
                j->prog.files_done++;
                next(j);
                return done + UNIT;
            }
            j->ph = C_REMOVE_SRC;
            break;
        case C_REMOVE_SRC:
            err = j->src->remove(j->src->ctx, s);
            if (again(j, err)) return done;
            if (err != E200_FS_OK) {
                fail(j, err, s, NULL);
                return done;
            }
            j->prog.files_done++;
            next(j);
            return done + UNIT;
        default: return done;
        }
    }
}

/* One step, or some of a copy. Returns the work done. */
static size_t run_one(e200_fsjob *j, size_t budget)
{
    const step st = j->steps[j->cur];
    e200_fs_err err;
    switch (st.op) {
    case OP_MKDIR: {
        const char *d = at(j, st.dst);
        set_name(j, d);
        if (j->ph == 0) {
            e200_fs_info there;
            err = j->dst->stat(j->dst->ctx, d, &there);
            if (again(j, err)) return 0;
            if (err == E200_FS_OK && there.kind != E200_FS_DIR) {
                fail(j, E200_FS_EXISTS, d, "A file has that name");
                return 0;
            }
            if (err == E200_FS_OK) {
                next(j);
                return UNIT;
            }
            if (err != E200_FS_MISSING) {
                fail(j, err, d, NULL);
                return 0;
            }
            j->ph = 1;
        }
        err = j->dst->mkdir(j->dst->ctx, d);
        if (again(j, err)) return 0;
        if (err != E200_FS_OK) {
            fail(j, err, d, NULL);
            return 0;
        }
        next(j);
        return UNIT;
    }
    case OP_COPY: return copy_some(j, &st, budget);
    case OP_REMOVE:
        set_name(j, at(j, st.src));
        err = j->src->remove(j->src->ctx, at(j, st.src));
        if (again(j, err)) return 0;
        if (err != E200_FS_OK && err != E200_FS_MISSING) {
            fail(j, err, at(j, st.src), NULL);
            return 0;
        }
        j->prog.files_done++;
        next(j);
        return UNIT;
    case OP_RMDIR:
        set_name(j, at(j, st.src));
        err = j->src->rmdir(j->src->ctx, at(j, st.src));
        if (again(j, err)) return 0;
        /* A moved directory stays if a file in it was left (No). */
        if (err != E200_FS_OK && err != E200_FS_MISSING && !st.move) {
            fail(j, err, at(j, st.src), NULL);
            return 0;
        }
        if (err == E200_FS_OK) j->prog.dirs_done++;
        next(j);
        return UNIT;
    case OP_RENAME:
        set_name(j, at(j, st.src));
        err = j->src->rename(j->src->ctx, at(j, st.src), at(j, st.dst));
        if (again(j, err)) return 0;
        if (err != E200_FS_OK) {
            fail(j, err, at(j, st.dst), NULL);
            return 0;
        }
        j->prog.files_done++;
        j->prog.bytes_done += st.size;
        next(j);
        return UNIT;
    }
    return UNIT;
}

e200_fsjob_state e200_fsjob_step(e200_fsjob *j, size_t budget)
{
    size_t used = 0;
    j->waiting = false;
    while ((used < budget || used == 0) && !j->waiting) {
        if (j->state == E200_FSJOB_SCANNING) {
            if (j->plan_phase == 0) {
                plan_target(j);
            } else if (j->plan_phase == 1) {
                plan_source(j);
            } else if (j->qhead < j->qlen) {
                scan_one(j);
            } else {
                plan_done(j);
                j->prog.name = "";
            }
            used += UNIT;
            continue;
        }
        if (j->state != E200_FSJOB_RUNNING) break;
        if (j->cur >= j->nsteps) {
            j->state = E200_FSJOB_DONE;
            j->prog.name = "";
            break;
        }
        size_t did = run_one(j, budget > used ? budget - used : 1);
        used += did ? did : UNIT;
    }
    return j->state;
}

bool e200_fsjob_waiting(const e200_fsjob *j)
{
    return j->waiting;
}

void e200_fsjob_make_target(e200_fsjob *j)
{
    j->make_target = true;
}

e200_fsjob_state e200_fsjob_state_of(const e200_fsjob *j)
{
    return j->state;
}

void e200_fsjob_progress_of(const e200_fsjob *j, e200_fsjob_progress *out)
{
    *out = j->prog;
    if (!out->name) out->name = "";
}

const char *e200_fsjob_asking(const e200_fsjob *j)
{
    return j->state == E200_FSJOB_ASK_REPLACE ? base_of(at(j, j->steps[j->cur].dst)) : "";
}

void e200_fsjob_answer(e200_fsjob *j, e200_fsjob_reply a)
{
    if (j->state != E200_FSJOB_ASK_REPLACE) return;
    switch (a) {
    case E200_FSJOB_CANCEL: e200_fsjob_cancel(j); return;
    case E200_FSJOB_NO:
        j->prog.bytes_done += j->steps[j->cur].size;
        j->prog.files_done++;
        j->skipped++;
        next(j);
        break;
    case E200_FSJOB_ALL: j->replace_all = true; break;
    default: j->answered = true; break;
    }
    j->state = E200_FSJOB_RUNNING;
}

void e200_fsjob_cancel(e200_fsjob *j)
{
    close_files(j, true);
    if (j->state != E200_FSJOB_DONE && j->state != E200_FSJOB_FAILED)
        j->state = E200_FSJOB_CANCELLED;
}

e200_fs_err e200_fsjob_error(const e200_fsjob *j, const char **name, const char **text)
{
    if (name) *name = j->err_name;
    if (text) *text = j->err_text ? j->err_text : "";
    return j->err;
}

void e200_fsjob_options(e200_fsjob *j, bool unchanged, bool overwrite)
{
    j->skip_unchanged = unchanged;
    j->replace_all = overwrite;
}

size_t e200_fsjob_unchanged(const e200_fsjob *j)
{
    return j->unchanged;
}

size_t e200_fsjob_skipped(const e200_fsjob *j)
{
    return j->skipped;
}

e200_fs_err e200_fs_make_dirs(const e200_fs *fs, const char *path)
{
    char p[E200_PATH_MAX];
    if (strlen(path) >= sizeof p) return E200_FS_BAD_NAME;
    strcpy(p, path);
    size_t len = strlen(p);
    /* Each part from the top, skipping the ones there. */
    for (size_t i = 1; i <= len; i++) {
        if (p[i] != '/' && p[i] != '\0') continue;
        char c = p[i];
        p[i] = '\0';
        e200_fs_info info;
        e200_fs_err err = fs->stat(fs->ctx, p, &info);
        if (err == E200_FS_MISSING) err = fs->mkdir(fs->ctx, p);
        else if (err == E200_FS_OK && info.kind != E200_FS_DIR) err = E200_FS_EXISTS;
        p[i] = c;
        if (err != E200_FS_OK) return err;
    }
    return E200_FS_OK;
}
