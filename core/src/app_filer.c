#define _POSIX_C_SOURCE 200809L /* localtime_r */
/* Filer (filer_app.h). */
#include "e200/filer_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "e200/font.h"
#include "e200/grid.h"
#include "e200/layout.h"
#include "e200/safefile.h"
#include "e200/utf8.h"
#include "e200/vault.h"

/* Columns below which the two windows do not fit side by side. */
#define SPLIT_COLS 76
/* While a job runs, each tick does slices of this much work until this
 * long has passed, so that keys (Esc) are still read about ten times a
 * second; and its box is drawn this often. */
#define JOB_BUDGET (32 * 1024)
#define JOB_TICK_MS 60
#define JOB_DRAW_MS 200

static void refresh(e200_filer_app *a);
static void refresh_server(e200_filer_app *a);
static bool on_server(const e200_filer_app *a, const e200_filer_pane *p);

/* "/" and a path relative to the server's root. False if too long. */
static bool slash_path(const char *rel, char *out, size_t cap)
{
    size_t n = strlen(rel);
    if (n + 2 > cap) return false;
    out[0] = '/';
    memcpy(out + 1, rel, n + 1);
    return true;
}

/* With E200_FILER_TRACE (the device build), a line to stderr for each
 * reading of the windows and each job: counts and times, never names. */
#ifdef E200_FILER_TRACE
#define TRACE(...) fprintf(stderr, __VA_ARGS__)
#else
#define TRACE(...)                                                                         \
    do {                                                                                   \
        if (0) fprintf(stderr, __VA_ARGS__);                                               \
    } while (0)
#endif

/* A clock for the log lines below, in milliseconds. */
static long long mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

void e200_filer_app_init(e200_filer_app *a, const e200_display_profile *profile, e200_host *host,
                         const char *root)
{
    memset(a, 0, sizeof *a);
    a->profile = *profile;
    a->font_px = e200_font_by_px(profile->default_font_px) ? profile->default_font_px : 16;
    a->host = host;
    snprintf(a->root, sizeof a->root, "%s", root);
    e200_filer_opts_init(&a->opts);
    for (int i = 0; i < 2; i++) e200_filer_pane_init(&a->pane[i], &e200_fs_local, a->root);
    a->split = true;
    a->narrow = profile->width / (unsigned)(a->font_px / 2) < SPLIT_COLS;
    a->remote_pane = a->connect_pane = -1;
    a->conn_sel = -1;
    a->rn = e200_rnote_new(a->root);
    /* Nothing is read until Filer first comes to the front (shown), so
     * that it costs nothing at start-up. */
}

static void view_close(e200_filer_app *a)
{
    free(a->view);
    free(a->view_lines);
    a->view = NULL;
    a->view_lines = NULL;
    a->view_len = a->view_nlines = a->view_top = 0;
    a->view_width = 0;
}

static void job_end(e200_filer_app *a)
{
    e200_fsjob_free(a->job);
    a->job = NULL;
    a->job_asked = false;
}

static void search_end(e200_filer_app *a)
{
    e200_filer_search_free(a->search);
    a->search = NULL;
}

void e200_filer_app_close(e200_filer_app *a)
{
    e200_rnote_free(a->rn); /* before the connection it may be using */
    a->rn = NULL;
    e200_remote_free(a->remote);
    a->remote = NULL;
    free(a->aliases);
    a->aliases = NULL;
    job_end(a);
    search_end(a);
    view_close(a);
    for (int i = 0; i < 2; i++) e200_filer_pane_free(&a->pane[i]);
}

static e200_filer_pane *cur(e200_filer_app *a)
{
    return &a->pane[a->active];
}

static e200_filer_pane *other(e200_filer_app *a)
{
    return &a->pane[1 - a->active];
}

static void set_msg(e200_filer_app *a, const char *text)
{
    snprintf(a->msg, sizeof a->msg, "%s", text);
}

/* Both windows read again, keeping what each had chosen. */
static void refresh(e200_filer_app *a)
{
    long long t0 = mono_ms();
    for (int i = 0; i < 2; i++) {
        e200_filer_pane *p = &a->pane[i];
        if (p->fs != &e200_fs_local) {
            /* On the server: made again from what was last read there. */
            e200_filer_read(p, &a->opts, NULL);
            continue;
        }
        if (e200_filer_read(p, &a->opts, NULL) != E200_FS_OK && p->rel[0]) {
            /* Its directory went away: back to the root. */
            p->rel[0] = '\0';
            e200_filer_read(p, &a->opts, NULL);
        }
    }
    long long t1 = mono_ms();
    const e200_fs *fs = &e200_fs_local;
    a->free_known = fs->free_space && fs->free_space(fs->ctx, a->root, &a->free_bytes);
    /* One line to the log, counts and times only (no names). */
    TRACE( "[e200-filer] read %zu+%zu entries %lld ms, room %s %lld ms\n",
            a->pane[0].count, a->pane[1].count, t1 - t0, a->free_known ? "known" : "unknown",
            mono_ms() - t1);
}

/* ---- Keys: small helpers ---------------------------------------------------- */

static bool is_plain(const e200_key_event *ev)
{
    return !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));
}

static const char *base_of(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

/* The entries Copy, Move and Delete take: the tagged ones, or the one
 * chosen. Their full paths go to `out` (each E200_PATH_MAX, malloc'd as
 * one block); returns the count, 0 for none. */
static size_t sources(e200_filer_app *a, char **block)
{
    e200_filer_pane *p = cur(a);
    size_t n = e200_filer_tagged(p);
    bool tagged = n > 0;
    if (!tagged) n = p->sel < p->count && !p->items[p->sel].up ? 1 : 0;
    *block = NULL;
    if (n == 0) return 0;
    char *b = malloc(n * E200_PATH_MAX);
    if (!b) return 0;
    size_t k = 0;
    for (size_t i = 0; i < p->count && k < n; i++) {
        if (tagged ? !p->items[i].tagged : i != p->sel) continue;
        if (!e200_filer_path(p, (long)i, b + k * E200_PATH_MAX, E200_PATH_MAX)) continue;
        k++;
    }
    *block = b;
    return k;
}

/* ---- Dialogs ---------------------------------------------------------------- */

enum {
    D_NONE,
    D_ERROR,
    D_COPY,
    D_MAKE_DIR, /* the target of a Copy or Move is not there: make it? */
    D_DELETE,
    D_RENAME,
    D_CREATE,
    D_FILTER,
    D_GOTO,
    D_SORT,
    D_REPLACE, /* a job asks about a file at the target */
    D_BACKUP,
    D_SEARCH,
    D_INFO,    /* a message, as Filer's Information box */
    D_HOSTKEY, /* a new host key: trust it? */
    D_SECRET   /* a password or passphrase for the connection */
};
enum { B_OK = 1, B_YES, B_NO, B_ALL };

static void dlg_begin(e200_filer_app *a, const char *title, int kind, int default_cmd)
{
    a->spec.title = title;
    a->spec.controls = a->ctl;
    a->spec.count = 0;
    a->spec.default_cmd = default_cmd;
    a->spec.bottom = false;
    a->dlg_kind = kind;
}

static void dlg_add(e200_filer_app *a, e200_dlg_kind kind, const char *label, e200_key key, int cmd)
{
    if (a->spec.count >= E200_DLG_MAX_CONTROLS) return;
    a->ctl[a->spec.count++] = (e200_dlg_control){kind, label, key, cmd};
}

static void dlg_open(e200_filer_app *a)
{
    e200_dialog_open(&a->dlg, &a->spec);
    a->mode = E200_FILER_DIALOG;
}

static void ok_cancel(e200_filer_app *a)
{
    dlg_add(a, E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL);
    dlg_add(a, E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK);
}

/* An error in Filer's box: a message and, on a second line, a name. */
static void error_box(e200_filer_app *a, const char *text, const char *name)
{
    snprintf(a->line[0], sizeof a->line[0], "%s", text);
    snprintf(a->line[1], sizeof a->line[1], "%s", name ? name : "");
    dlg_begin(a, "Error", D_ERROR, B_OK);
    dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
    if (a->line[1][0]) dlg_add(a, E200_DLG_TEXT, a->line[1], E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK);
    dlg_open(a);
}

static void fs_error(e200_filer_app *a, e200_fs_err err, const char *name)
{
    error_box(a, e200_fs_err_text(err), name);
}

static void open_copy(e200_filer_app *a, e200_fsjob_kind kind)
{
    char *b;
    size_t n = sources(a, &b);
    if (n == 0) {
        set_msg(a, "Nothing chosen");
        return;
    }
    if (n == 1)
        snprintf(a->line[0], sizeof a->line[0], "Source: %s", base_of(b));
    else
        snprintf(a->line[0], sizeof a->line[0], "Source: %zu selected", n);
    free(b);
    a->job_kind = kind;
    dlg_begin(a, kind == E200_FSJOB_MOVE ? "File Move" : "File Copy", D_COPY, B_OK);
    dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_FIELD, "&To", E200_KEY_NONE, 0);
    ok_cancel(a);
    dlg_open(a);
    char shown[E200_PATH_MAX];
    e200_filer_shown_path(other(a), shown, sizeof shown);
    e200_dialog_set_text(&a->dlg, 1, shown);
    a->dlg.focus = 1;
}

static void open_delete(e200_filer_app *a)
{
    e200_filer_pane *p = cur(a);
    e200_filer_counts c;
    memset(&c, 0, sizeof c);
    size_t tagged = e200_filer_tagged(p);
    if (tagged) {
        e200_filer_count(p, true, &c);
        snprintf(a->line[0], sizeof a->line[0], "Delete %zu file%s and %zu director%s?", c.files,
                 c.files == 1 ? "" : "s", c.dirs, c.dirs == 1 ? "y" : "ies");
        if (c.dirs == 0)
            snprintf(a->line[0], sizeof a->line[0], "Delete %zu file%s?", c.files,
                     c.files == 1 ? "" : "s");
        else if (c.files == 0)
            snprintf(a->line[0], sizeof a->line[0], "Delete %zu director%s?", c.dirs,
                     c.dirs == 1 ? "y" : "ies");
    } else if (p->sel < p->count && !p->items[p->sel].up) {
        c.dirs = p->items[p->sel].info.kind == E200_FS_DIR;
        snprintf(a->line[0], sizeof a->line[0], "Delete %s?", e200_filer_name(p, p->sel));
    } else {
        set_msg(a, "Nothing chosen");
        return;
    }
    dlg_begin(a, "File Delete", D_DELETE, B_OK);
    dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
    if (c.dirs) dlg_add(a, E200_DLG_TEXT, "Directories go with all they hold.", E200_KEY_NONE, 0);
    ok_cancel(a); /* Cancel first: Enter does not delete */
    dlg_open(a);
}

static void open_field(e200_filer_app *a, int kind, const char *title, const char *label,
                       const char *text)
{
    dlg_begin(a, title, kind, B_OK);
    dlg_add(a, E200_DLG_FIELD, label, E200_KEY_NONE, 0);
    ok_cancel(a);
    dlg_open(a);
    e200_dialog_set_text(&a->dlg, 0, text);
}

static void open_rename(e200_filer_app *a)
{
    e200_filer_pane *p = cur(a);
    if (p->sel >= p->count || p->items[p->sel].up) {
        set_msg(a, "Nothing chosen");
        return;
    }
    open_field(a, D_RENAME, "Rename", "&New name", e200_filer_base(p, p->sel));
}

static void open_sort(e200_filer_app *a)
{
    dlg_begin(a, "Sort", D_SORT, B_OK);
    dlg_add(a, E200_DLG_RADIO, "&Filename", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_RADIO, "&Extension", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_RADIO, "&Date", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_RADIO, "&Size", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_CHECK, "Desce&nding", E200_KEY_NONE, 0);
    ok_cancel(a);
    dlg_open(a);
    a->dlg.checked[a->opts.sort] = true;
    a->dlg.focus = (int)a->opts.sort;
    a->dlg.checked[4] = a->opts.descending;
}

static void open_replace(e200_filer_app *a)
{
    snprintf(a->line[0], sizeof a->line[0], "%s", e200_fsjob_asking(a->job));
    dlg_begin(a, "Replace", D_REPLACE, B_NO);
    dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_TEXT, "is there already. Replace it?", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_BUTTON, "&Yes", E200_KEY_F3, B_YES);
    dlg_add(a, E200_DLG_BUTTON, "&No", E200_KEY_F6, B_NO);
    dlg_add(a, E200_DLG_BUTTON, "&All", E200_KEY_NONE, B_ALL);
    dlg_add(a, E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL);
    dlg_open(a);
    a->dlg.focus = 3; /* No */
    a->job_asked = true;
}

/* ---- Jobs ------------------------------------------------------------------- */

/* A job on `n` paths in `b` (each E200_PATH_MAX; freed here). */
static void start_job_on(e200_filer_app *a, e200_fsjob_kind kind, char *b, size_t n,
                         const char *target, bool as_name)
{
    const char **list = malloc(n * sizeof *list);
    if (!list) {
        free(b);
        fs_error(a, E200_FS_NO_MEMORY, NULL);
        return;
    }
    for (size_t i = 0; i < n; i++) list[i] = b + i * E200_PATH_MAX;
    const e200_fs *dst = a->job_dst ? a->job_dst : cur(a)->fs;
    a->job_dst = NULL;
    a->job = e200_fsjob_new(kind, cur(a)->fs, dst, list, n, target, as_name);
    free(list);
    free(b);
    if (!a->job) {
        fs_error(a, E200_FS_NO_MEMORY, NULL);
        return;
    }
    a->job_backup = false;
    a->job_kind = kind;
    a->job_asked = false;
    a->job_drawn_ms = 0;
    a->job_start_ms = mono_ms();
    a->mode = E200_FILER_JOB;
}

static void start_job(e200_filer_app *a, e200_fsjob_kind kind, const char *target, bool as_name)
{
    char *b;
    size_t n = sources(a, &b);
    if (n == 0) return;
    start_job_on(a, kind, b, n, target, as_name);
}

/* The job has ended: say how, and show the directories as they are now. */
static void job_finish(e200_filer_app *a)
{
    e200_fsjob_state st = e200_fsjob_state_of(a->job);
    e200_fsjob_progress pr;
    e200_fsjob_progress_of(a->job, &pr);
    const char *name = "", *text = "";
    e200_fsjob_error(a->job, &name, &text);
    size_t skipped = e200_fsjob_skipped(a->job);
    char err_name[128];
    snprintf(err_name, sizeof err_name, "%s", name);
    char err_text[E200_DLG_TEXT_MAX];
    snprintf(err_text, sizeof err_text, "%s", text);
    e200_fsjob_kind kind = a->job_kind;
    bool backup = a->job_backup;
    size_t unchanged = e200_fsjob_unchanged(a->job);
    long long ms = mono_ms() - a->job_start_ms;
    TRACE( "[e200-filer] %s %s: %zu of %zu files, %llu bytes, %lld ms\n",
            backup ? "backup" : kind == E200_FSJOB_COPY ? "copy" : kind == E200_FSJOB_MOVE ? "move" : "delete",
            st == E200_FSJOB_DONE ? "done" : st == E200_FSJOB_FAILED ? "failed" : "stopped",
            pr.files_done, pr.files_total, pr.bytes_done, ms);
    job_end(a);
    a->mode = E200_FILER_MAIN;
    if (st == E200_FSJOB_DONE) e200_filer_tag_all(cur(a), false);
    refresh(a);
    refresh_server(a);
    if (st == E200_FSJOB_FAILED) {
        error_box(a, err_text, err_name[0] ? err_name : NULL);
        return;
    }
    if (st == E200_FSJOB_CANCELLED) {
        set_msg(a, "Stopped");
        return;
    }
    const char *verb = kind == E200_FSJOB_COPY ? "Copied" : kind == E200_FSJOB_MOVE ? "Moved"
                                                                                   : "Deleted";
    size_t done = pr.files_done - skipped - unchanged;
    if (backup && (unchanged || skipped))
        snprintf(a->msg, sizeof a->msg, "Backed up %zu, %zu unchanged", done, unchanged + skipped);
    else if (backup)
        snprintf(a->msg, sizeof a->msg, "Backed up %zu file%s", done, done == 1 ? "" : "s");
    else if (kind == E200_FSJOB_DELETE && pr.dirs_done && done)
        snprintf(a->msg, sizeof a->msg, "Deleted %zu file%s, %zu dir%s", done, done == 1 ? "" : "s",
                 pr.dirs_done, pr.dirs_done == 1 ? "" : "s");
    else if (kind == E200_FSJOB_DELETE && pr.dirs_done)
        snprintf(a->msg, sizeof a->msg, "Deleted %zu director%s", pr.dirs_done,
                 pr.dirs_done == 1 ? "y" : "ies");
    else if (skipped)
        snprintf(a->msg, sizeof a->msg, "%s %zu, %zu left", verb, done, skipped);
    else
        snprintf(a->msg, sizeof a->msg, "%s %zu file%s", verb, done, done == 1 ? "" : "s");
}

/* Copy or Move with the place typed. With the server on either side,
 * the place is on the other window's side, from its directory. */
static void copy_to(e200_filer_app *a, const char *typed)
{
    char rel[E200_PATH_MAX], full[E200_PATH_MAX];
    bool server = on_server(a, cur(a)) || on_server(a, other(a));
    const e200_filer_pane *base = server ? other(a) : cur(a);
    if (!e200_filer_resolve(base->rel, typed, rel, sizeof rel)) {
        error_box(a, server && on_server(a, other(a)) ? "Not a place on the server" : "Not on the card",
                  typed);
        return;
    }
    if (on_server(a, other(a))) {
        /* Into a directory on the server; the job finds whether it is there. */
        if (!slash_path(rel, full, sizeof full)) {
            error_box(a, "Bad name", typed);
            return;
        }
        a->job_dst = other(a)->fs;
        start_job(a, a->job_kind, full, false);
        return;
    }
    if (!(rel[0] ? e200_path_join(full, sizeof full, a->root, rel)
                 : (snprintf(full, sizeof full, "%s", a->root) > 0))) {
        error_box(a, "Not on the card", typed);
        return;
    }
    a->job_dst = &e200_fs_local;
    e200_filer_pane *p = cur(a);
    size_t n = e200_filer_tagged(p);
    bool one = n == 1 || (n == 0 && p->sel < p->count && !p->items[p->sel].up);
    bool one_file = false;
    for (size_t i = 0; one && i < p->count; i++)
        if (n ? p->items[i].tagged : i == p->sel) one_file = p->items[i].info.kind == E200_FS_FILE;
    e200_fs_info info;
    e200_fs_err err = e200_fs_local.stat(NULL, full, &info);
    size_t tl = strlen(typed);
    bool dir_meant = tl > 0 && typed[tl - 1] == '/';
    if (err == E200_FS_OK && info.kind == E200_FS_DIR) {
        start_job(a, a->job_kind, full, false);
    } else if (err == E200_FS_OK && one_file) {
        start_job(a, a->job_kind, full, true); /* onto that file, after asking */
    } else if (err == E200_FS_OK) {
        error_box(a, "Not a directory", typed);
    } else if (err != E200_FS_MISSING) {
        fs_error(a, err, typed);
    } else {
        char parent[E200_PATH_MAX];
        e200_path_dir(full, parent, sizeof parent);
        e200_fs_info pi;
        if (one && !dir_meant && e200_fs_local.stat(NULL, parent, &pi) == E200_FS_OK &&
            pi.kind == E200_FS_DIR) {
            start_job(a, a->job_kind, full, true); /* a new name */
            return;
        }
        snprintf(a->job_target, sizeof a->job_target, "%s", full);
        snprintf(a->line[0], sizeof a->line[0], "/%.90s does not exist.", rel);
        dlg_begin(a, "Create Directory", D_MAKE_DIR, B_YES);
        dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
        dlg_add(a, E200_DLG_TEXT, "Create it?", E200_KEY_NONE, 0);
        dlg_add(a, E200_DLG_BUTTON, "&Yes", E200_KEY_F3, B_YES);
        dlg_add(a, E200_DLG_BUTTON, "&No", E200_KEY_F6, B_NO);
        dlg_open(a);
    }
}

/* ---- The other commands ----------------------------------------------------- */

static bool name_ok(const char *name)
{
    if (!name[0] || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return false;
    for (const char *p = name; *p; p++)
        if (*p == '/' || *p == '\\' || (unsigned char)*p < 0x20) return false;
    return true;
}

static void do_rename(e200_filer_app *a, const char *typed)
{
    e200_filer_pane *p = cur(a);
    char name[E200_DLG_TEXT_MAX];
    snprintf(name, sizeof name, "%s", typed);
    size_t n = strlen(name);
    while (n > 0 && name[n - 1] == ' ') name[--n] = '\0';
    if (!name_ok(name)) {
        error_box(a, "Bad name", typed);
        return;
    }
    char from[E200_PATH_MAX], to[E200_PATH_MAX], dir[E200_PATH_MAX];
    bool ok = e200_filer_path(p, (long)p->sel, from, sizeof from);
    if (ok) e200_path_dir(from, dir, sizeof dir);
    if (!ok || !e200_path_join(to, sizeof to, dir, name)) {
        error_box(a, "Bad name", typed);
        return;
    }
    if (strcmp(from, to) == 0) return;
    if (on_server(a, p)) {
        /* Answered later: the tick follows it. */
        a->pend = 1;
        snprintf(a->pend_a, sizeof a->pend_a, "%s", from);
        snprintf(a->pend_b, sizeof a->pend_b, "%s", to);
        snprintf(a->pend_select, sizeof a->pend_select, "%s", name);
        p->fs->rename(p->fs->ctx, from, to);
        return;
    }
    e200_fs_err err = e200_fs_local.rename(NULL, from, to);
    if (err != E200_FS_OK) {
        fs_error(a, err, name);
        return;
    }
    /* Chosen again by its new name (in a tree, under its own parent). */
    char again[E200_PATH_MAX];
    const char *old = e200_filer_name(p, p->sel);
    const char *slash = strrchr(old, '/');
    if (slash)
        snprintf(again, sizeof again, "%.*s/%s", (int)(slash - old), old, name);
    else
        snprintf(again, sizeof again, "%s", name);
    e200_filer_read(p, &a->opts, again);
    e200_filer_read(other(a), &a->opts, NULL);
}

static void do_create(e200_filer_app *a, const char *typed)
{
    char rel[E200_PATH_MAX], full[E200_PATH_MAX];
    if (on_server(a, cur(a))) {
        /* One directory, in a directory that is there. */
        if (!e200_filer_resolve(cur(a)->rel, typed, rel, sizeof rel) || !rel[0]) {
            error_box(a, "Bad name", typed);
            return;
        }
        a->pend = 2;
        if (!slash_path(rel, a->pend_a, sizeof a->pend_a)) {
            a->pend = 0;
            error_box(a, "Bad name", typed);
            return;
        }
        const char *in = cur(a)->rel[0] ? e200_path_inside(cur(a)->rel, rel) : rel;
        snprintf(a->pend_select, sizeof a->pend_select, "%s", in && !strchr(in, '/') ? in : "");
        cur(a)->fs->mkdir(cur(a)->fs->ctx, a->pend_a);
        return;
    }
    if (!e200_filer_resolve(cur(a)->rel, typed, rel, sizeof rel) || !rel[0] ||
        !e200_path_join(full, sizeof full, a->root, rel)) {
        error_box(a, "Bad name", typed);
        return;
    }
    e200_fs_info info;
    if (e200_fs_local.stat(NULL, full, &info) == E200_FS_OK) {
        error_box(a, "Name already used", typed);
        return;
    }
    e200_fs_err err = e200_fs_make_dirs(&e200_fs_local, full);
    if (err != E200_FS_OK) {
        fs_error(a, err, typed);
        return;
    }
    /* Choose the first new part, if it is in this directory. */
    const char *in = cur(a)->rel[0] ? e200_path_inside(cur(a)->rel, rel) : rel;
    char first[E200_PATH_MAX] = "";
    if (in) {
        snprintf(first, sizeof first, "%s", in);
        char *s = strchr(first, '/');
        if (s) *s = '\0';
    }
    e200_filer_read(cur(a), &a->opts, first[0] ? first : NULL);
    e200_filer_read(other(a), &a->opts, NULL);
}

static e200_fs_err pane_go(e200_filer_app *a, e200_filer_pane *p, const char *rel,
                           const char *select);
static bool on_server(const e200_filer_app *a, const e200_filer_pane *p);

static void do_goto(e200_filer_app *a, const char *typed)
{
    char rel[E200_PATH_MAX], full[E200_PATH_MAX];
    if (on_server(a, cur(a))) {
        /* A directory on the server, read before the window moves. */
        if (!e200_filer_resolve(cur(a)->rel, typed, rel, sizeof rel)) {
            error_box(a, "Not a place on the server", typed);
            return;
        }
        pane_go(a, cur(a), rel, NULL);
        return;
    }
    if (!e200_filer_resolve(cur(a)->rel, typed, rel, sizeof rel) ||
        !(rel[0] ? e200_path_join(full, sizeof full, a->root, rel)
                 : (snprintf(full, sizeof full, "%s", a->root) > 0))) {
        error_box(a, "Not on the card", typed);
        return;
    }
    e200_fs_info info;
    e200_fs_err err = e200_fs_local.stat(NULL, full, &info);
    if (err != E200_FS_OK) {
        fs_error(a, err, typed);
        return;
    }
    if (info.kind == E200_FS_DIR) {
        err = e200_filer_go(cur(a), &a->opts, rel, NULL);
    } else {
        char parent[E200_PATH_MAX];
        const char *slash = strrchr(rel, '/');
        if (slash) {
            memcpy(parent, rel, (size_t)(slash - rel));
            parent[slash - rel] = '\0';
        } else {
            parent[0] = '\0';
        }
        err = e200_filer_go(cur(a), &a->opts, parent, base_of(rel));
    }
    if (err != E200_FS_OK) fs_error(a, err, typed);
}

static void set_filter(e200_filer_app *a, const char *typed)
{
    while (*typed == ' ') typed++;
    snprintf(a->opts.filter, sizeof a->opts.filter, "%.63s", typed[0] ? typed : "*");
    refresh(a);
}

/* ---- File View -------------------------------------------------------------- */

static void view_layout(e200_filer_app *a, const e200_font *font, int width);

/* File View of the file at `path`, shown as `name`. */
static void open_view_path(e200_filer_app *a, const char *path, const char *name)
{
    e200_fs_info info;
    e200_fs_err err = e200_fs_local.stat(NULL, path, &info);
    if (err != E200_FS_OK) {
        fs_error(a, err, name);
        return;
    }
    if (info.kind != E200_FS_FILE) {
        error_box(a, "Cannot view a directory", NULL);
        return;
    }
    void *f = e200_fs_local.open(NULL, path, false, &err);
    if (!f) {
        fs_error(a, err, name);
        return;
    }
    uint64_t size = info.size;
    size_t want = size > E200_FILER_VIEW_MAX ? E200_FILER_VIEW_MAX : (size_t)size;
    view_close(a);
    a->view = malloc(want + 1);
    if (!a->view) {
        e200_fs_local.close(NULL, f);
        fs_error(a, E200_FS_NO_MEMORY, NULL);
        return;
    }
    size_t got = 0;
    while (got < want) {
        long n = e200_fs_local.read(NULL, f, a->view + got, want - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    e200_fs_local.close(NULL, f);
    a->view[got] = '\0';
    a->view_len = got;
    a->view_cut = size > got;
    snprintf(a->view_name, sizeof a->view_name, "%s", name);
    a->mode = E200_FILER_VIEW;
    /* Laid out now for the screen last drawn, so that keys that come
     * before the first drawing (PgDn right after F8) find the lines. */
    if (a->font && a->content_cols > 0) view_layout(a, (const e200_font *)a->font, a->content_cols);
}

static void open_view(e200_filer_app *a)
{
    e200_filer_pane *p = cur(a);
    char path[E200_PATH_MAX];
    if (p->sel >= p->count || p->items[p->sel].info.kind != E200_FS_FILE) {
        error_box(a, "Cannot view a directory", NULL);
        return;
    }
    if (!e200_filer_path(p, (long)p->sel, path, sizeof path)) return;
    a->view_from_results = false;
    open_view_path(a, path, e200_filer_name(p, p->sel));
}

static bool push_line(e200_filer_app *a, size_t *cap, size_t at)
{
    if (a->view_nlines == *cap) {
        size_t n = *cap ? *cap * 2 : 256;
        size_t *l = realloc(a->view_lines, n * sizeof *l);
        if (!l) return false;
        a->view_lines = l;
        *cap = n;
    }
    a->view_lines[a->view_nlines++] = at;
    return true;
}

static int char_cells(const e200_font *font, uint32_t cp, int col)
{
    if (cp == '\t') return 8 - col % 8;
    if (cp == '\r') return 0;
    if (cp < 0x20 || cp == 0x7F) return 1;
    int w = e200_font_cells(font, cp);
    return w > 0 ? w : 1;
}

/* Where each screen line starts, wrapped to `width` at blanks where it
 * can. */
static void view_layout(e200_filer_app *a, const e200_font *font, int width)
{
    free(a->view_lines);
    a->view_lines = NULL;
    a->view_nlines = 0;
    size_t cap = 0;
    a->view_width = width;
    a->view_font = font;
    if (!push_line(a, &cap, 0)) return;
    const char *end = a->view + a->view_len;
    size_t start = 0, i = 0, brk = 0;
    int cells = 0;
    while (i < a->view_len) {
        const char *p = a->view + i;
        uint32_t cp = e200_utf8_next(&p, end);
        size_t nx = (size_t)(p - a->view);
        if (cp == '\n') {
            if (nx < a->view_len && !push_line(a, &cap, nx)) return;
            start = i = nx;
            cells = 0;
            brk = 0;
            continue;
        }
        int w = char_cells(font, cp, cells);
        if (cells + w > width && cells > 0) {
            size_t at = brk > start ? brk : i;
            if (!push_line(a, &cap, at)) return;
            start = i = at;
            cells = 0;
            brk = 0;
            continue;
        }
        cells += w;
        if (cp == ' ') brk = nx;
        i = nx;
    }
}

static void view_key(e200_filer_app *a, const e200_key_event *ev)
{
    size_t rows = a->content_rows > 1 ? (size_t)a->content_rows : 1;
    size_t page = rows > 1 ? rows - 1 : 1;
    size_t last = a->view_nlines > rows ? a->view_nlines - rows : 0;
    switch (ev->key) {
    case E200_KEY_UP:
        if (a->view_top > 0) a->view_top--;
        break;
    case E200_KEY_DOWN:
        if (a->view_top < last) a->view_top++;
        break;
    case E200_KEY_PAGE_UP: a->view_top = a->view_top > page ? a->view_top - page : 0; break;
    case E200_KEY_PAGE_DOWN: a->view_top = a->view_top + page < last ? a->view_top + page : last; break;
    case E200_KEY_HOME: a->view_top = 0; break;
    case E200_KEY_END: a->view_top = last; break;
    case E200_KEY_ESC:
    case E200_KEY_F8:
    case E200_KEY_F9:
    case E200_KEY_BACKSPACE:
        view_close(a);
        a->mode = a->view_from_results && a->search ? E200_FILER_RESULTS : E200_FILER_MAIN;
        break;
    default: break;
    }
}

/* ---- Menus ------------------------------------------------------------------ */

enum {
    FC_COPY = 1,
    FC_MOVE,
    FC_DELETE,
    FC_RENAME,
    FC_CREATE,
    FC_EXIT,
    FC_SPLIT,
    FC_FULL,
    FC_LIST,
    FC_TREE,
    FC_SYNC,
    FC_UNSYNC,
    FC_BACKUP,
    FC_SEARCH,
    FC_VIEW,
    FC_HIDDEN,
    FC_FILTER,
    FC_SORT,
    FC_GOTO,
    FC_TAG_ALL,
    FC_UNTAG_ALL,
    FC_HELP,
    FC_HELP_KEYS,
    FC_HELP_HELP,
    FC_ABOUT,
    FC_LOCAL,
    FC_REMOTE,
    FC_CONNECT,
    FC_DISCONNECT
};

static const e200_menu_item file_items[] = {
    {"&Copy...", "F2", FC_COPY},       {"&Move...", "F3", FC_MOVE},
    {"&Delete...", "Del", FC_DELETE},  {"Re&name...", NULL, FC_RENAME},
    {"&Backup...", NULL, FC_BACKUP},   {"Crea&te Dir...", NULL, FC_CREATE},
    {NULL, NULL, 0},
    {"E&xit", "Ctrl+Q", FC_EXIT},
};
static const e200_menu_item view_items[] = {
    {"&Full Screen", "F7", FC_FULL},
    {"&Split Screen", "F7", FC_SPLIT},
    {NULL, NULL, 0},
    {"File &List", "F9", FC_LIST},
    {"Directory &Tree", "F9", FC_TREE},
    {NULL, NULL, 0},
    {"S&ync", "F8", FC_SYNC},
    {"U&nsync", "F8", FC_UNSYNC},
    {"File &View", "F8", FC_VIEW},
    {NULL, NULL, 0},
    {"&Hidden Files", NULL, FC_HIDDEN},
    {NULL, NULL, 0},
    {"L&ocal", "F6", FC_LOCAL},
    {"&Remote", "F6", FC_REMOTE},
};
static const e200_menu_item comms_items[] = {
    {"&Connect...", "F10", FC_CONNECT},
    {"&Disconnect", "F10", FC_DISCONNECT},
};
static const e200_menu_item options_items[] = {
    {"&Filter...", "F4", FC_FILTER}, {"&Sort...", NULL, FC_SORT},
    {"&Goto...", "F5", FC_GOTO},     {"Text S&earch...", NULL, FC_SEARCH},
    {NULL, NULL, 0},
    {"&Tag All", NULL, FC_TAG_ALL},  {"&Untag All", NULL, FC_UNTAG_ALL},
};
static const e200_menu_item help_items[] = {
    {"&Index...", "F1", FC_HELP},
    {NULL, NULL, 0},
    {"&Keys...", NULL, FC_HELP_KEYS},
    {"How to Use &Help...", NULL, FC_HELP_HELP},
    {NULL, NULL, 0},
    {"&About Filer...", NULL, FC_ABOUT},
};
#define ITEMS(x) x, (int)(sizeof x / sizeof x[0]), 0
static const e200_menu filer_menus[] = {
    {"&File", ITEMS(file_items)},
    {"&View", ITEMS(view_items)},
    {"&Options", ITEMS(options_items)},
    {"&Comms", ITEMS(comms_items)},
    {"&Quit", NULL, 0, FC_EXIT},
    {"&Help", ITEMS(help_items)},
};
#undef ITEMS

static unsigned filer_flags(const void *ctx, int cmd)
{
    const e200_filer_app *a = ctx;
    const e200_filer_pane *p = &a->pane[a->active];
    switch (cmd) {
    case FC_FULL: return a->narrow ? E200_MENU_DISABLED : !a->split ? E200_MENU_CHECKED : 0u;
    case FC_SPLIT: return a->narrow ? E200_MENU_DISABLED : a->split ? E200_MENU_CHECKED : 0u;
    case FC_LIST: return !p->tree ? E200_MENU_CHECKED : a->sync ? E200_MENU_DISABLED : 0u;
    case FC_TREE: return p->tree ? E200_MENU_CHECKED : a->sync ? E200_MENU_DISABLED : 0u;
    case FC_SYNC: return p->tree && !a->sync ? 0u : E200_MENU_DISABLED;
    case FC_UNSYNC: return a->sync ? 0u : E200_MENU_DISABLED;
    case FC_VIEW: return p->tree ? E200_MENU_DISABLED : 0u;
    case FC_HIDDEN: return a->opts.hidden ? E200_MENU_CHECKED : 0u;
    case FC_LOCAL:
        return a->remote && a->remote_pane == a->active ? 0u : E200_MENU_CHECKED;
    case FC_REMOTE:
        return a->remote && a->remote_pane == a->active ? E200_MENU_CHECKED : 0u;
    case FC_CONNECT: return a->remote ? E200_MENU_DISABLED : 0u;
    case FC_DISCONNECT: return a->remote ? 0u : E200_MENU_DISABLED;
    default: return 0;
    }
}

static e200_menu_bar filer_bar(const e200_filer_app *a)
{
    e200_menu_bar bar = {filer_menus, (int)(sizeof filer_menus / sizeof filer_menus[0]),
                         filer_flags, a};
    return bar;
}

static void open_help(e200_filer_app *a, const char *page)
{
    e200_help_open(&a->help, &e200_filer_help, page);
    a->mode = E200_FILER_HELP;
}

/* ---- The server (step 19d) -------------------------------------------------- */

void e200_filer_app_set_ssh(e200_filer_app *a, const e200_ssh_ops *ops, const char *key_file,
                            const char *known_hosts, const char *ssh_config)
{
    a->ssh_ops = ops;
    snprintf(a->ssh_key, sizeof a->ssh_key, "%s", key_file ? key_file : "");
    a->known_hosts = known_hosts;
    a->ssh_config = ssh_config;
}

static bool on_server(const e200_filer_app *a, const e200_filer_pane *p)
{
    return a->remote && a->remote_pane >= 0 && p == &a->pane[a->remote_pane];
}

/* What is not done on the server yet (19e): true, with a message, if
 * `cmd` would need it. */
static bool refused(e200_filer_app *a, int cmd)
{
    bool here = on_server(a, cur(a)), there = on_server(a, other(a));
    bool no;
    switch (cmd) {
    case FC_COPY:
    case FC_MOVE:
    case FC_DELETE:
    case FC_RENAME:
    case FC_CREATE:
    case FC_BACKUP:
        if ((here || there) && (a->pend || (a->rn && e200_rnote_busy(a->rn)))) {
            set_msg(a, "Busy");
            return true;
        }
        no = false;
        break;
    case FC_SEARCH:
    case FC_VIEW:
    case FC_TREE: no = here; break;
    case FC_SYNC: no = here || there; break;
    default: no = false; break;
    }
    if (no) set_msg(a, "Not on the server yet");
    return no;
}

static const char *ssh_error_text(e200_ssh_error err)
{
    switch (err) {
    case E200_SSH_ERR_NO_SSH: return "This device has no SSH";
    case E200_SSH_ERR_CONNECT: return "Could not connect";
    case E200_SSH_ERR_HANDSHAKE: return "The SSH handshake failed";
    case E200_SSH_ERR_HOST_CHANGED: return "THE HOST KEY HAS CHANGED";
    case E200_SSH_ERR_HOST_REFUSED: return "Host key not trusted";
    case E200_SSH_ERR_AUTH: return "Login failed";
    case E200_SSH_ERR_SFTP: return "The server gave no SFTP";
    case E200_SSH_ERR_CANCELLED: return "Disconnected";
    default: return "Connection lost";
    }
}

/* The directory `rel` (from "/") as the server's path. */
static void server_path(const char *rel, char *out, size_t cap)
{
    snprintf(out, cap, "/%s", rel);
}

/* Read `rel` on the server for window i, choosing `select`; the window
 * moves there once it has come. `to_server`: the window comes over from
 * the card with it. */
static void server_go(e200_filer_app *a, int i, const char *rel, const char *select,
                      bool to_server)
{
    char dir[E200_PATH_MAX];
    server_path(rel, dir, sizeof dir);
    if (!e200_remote_read(a->remote, dir)) {
        error_box(a, "Not on the server", dir);
        return;
    }
    a->rgo = true;
    a->rgo_pane = i;
    a->rgo_switch = to_server;
    snprintf(a->rgo_rel, sizeof a->rgo_rel, "%s", rel);
    snprintf(a->rgo_select, sizeof a->rgo_select, "%s", select ? select : "");
}

/* Window i back to the card, where it was. */
static void to_card(e200_filer_app *a, int i)
{
    e200_filer_pane *p = &a->pane[i];
    if (a->remote_pane == i) {
        if (on_server(a, p)) {
            snprintf(a->remote_rel, sizeof a->remote_rel, "%s", p->rel);
            a->remote_rel_known = true;
        }
        a->remote_pane = -1;
    }
    if (a->rgo && a->rgo_pane == i) a->rgo = false;
    p->fs = &e200_fs_local;
    p->root = a->root;
    p->tree = false;
    e200_filer_tag_all(p, false);
    if (e200_filer_go(p, &a->opts, a->local_rel[i], NULL) != E200_FS_OK) {
        p->rel[0] = '\0';
        e200_filer_read(p, &a->opts, NULL);
    }
}

/* Window i to the server: where it was there, else the home directory. */
static void to_server(e200_filer_app *a, int i)
{
    if (a->remote_pane >= 0 && a->remote_pane != i) to_card(a, a->remote_pane);
    if (a->sync) a->sync = false;
    const char *home = e200_remote_home(a->remote);
    server_go(a, i, a->remote_rel_known ? a->remote_rel : home[0] == '/' ? home + 1 : home, NULL,
              true);
}

/* A reading on the server has come: the window moves there. */
static void server_arrived(e200_filer_app *a, e200_fs_err err, const char *dir)
{
    if (!a->rgo) return;
    a->rgo = false;
    int i = a->rgo_pane;
    e200_filer_pane *p = &a->pane[i];
    if (err != E200_FS_OK) {
        fs_error(a, err, dir);
        return;
    }
    if (a->rgo_switch && !on_server(a, p)) {
        memcpy(a->local_rel[i], p->rel, sizeof a->local_rel[i]); /* the same size */
        p->fs = e200_remote_fs(a->remote);
        p->root = "/";
        p->tree = false;
        p->rel[0] = '\0';
        a->remote_pane = i;
    }
    err = e200_filer_go(p, &a->opts, a->rgo_rel, a->rgo_select[0] ? a->rgo_select : NULL);
    if (err != E200_FS_OK) fs_error(a, err, dir);
    snprintf(a->remote_rel, sizeof a->remote_rel, "%s", p->rel);
    a->remote_rel_known = true;
}

static void disconnect(e200_filer_app *a)
{
    if (a->job && a->remote) {
        /* A job on the server stops with it; the card's side is put right. */
        e200_fsjob_cancel(a->job);
        job_end(a);
        a->mode = E200_FILER_MAIN;
    }
    a->pend = 0;
    if (a->rn) e200_rnote_disconnected(a->rn);
    a->rn_connected = false;
    if (a->remote_pane >= 0) to_card(a, a->remote_pane);
    e200_remote_free(a->remote);
    a->remote = NULL;
    a->remote_pane = a->connect_pane = -1;
    a->remote_rel_known = false;
    a->rgo = false;
    a->answered = false;
    if (a->mode == E200_FILER_DIALOG && (a->dlg_kind == D_HOSTKEY || a->dlg_kind == D_SECRET)) {
        e200_dialog_wipe(&a->dlg);
        a->dlg_kind = D_NONE;
        a->mode = E200_FILER_MAIN;
    }
}

/* Go to `rel` in window p, on the card at once or on the server once read. */
static e200_fs_err pane_go(e200_filer_app *a, e200_filer_pane *p, const char *rel,
                           const char *select)
{
    if (on_server(a, p)) {
        server_go(a, (int)(p - a->pane), rel, select, false);
        return E200_FS_OK;
    }
    return e200_filer_go(p, &a->opts, rel, select);
}

/* Up one directory in window p, the one left chosen. */
static void pane_up(e200_filer_app *a, e200_filer_pane *p)
{
    if (!on_server(a, p)) {
        e200_filer_up(p, &a->opts);
        return;
    }
    if (!p->rel[0]) return;
    char parent[E200_PATH_MAX];
    const char *slash = strrchr(p->rel, '/');
    size_t n = slash ? (size_t)(slash - p->rel) : 0;
    memcpy(parent, p->rel, n);
    parent[n] = '\0';
    server_go(a, (int)(p - a->pane), parent, slash ? slash + 1 : p->rel, false);
}

/* The window on the server read again (after a job or a change), keeping
 * the entry chosen. */
static void refresh_server(e200_filer_app *a)
{
    if (!a->remote || a->remote_pane < 0) return;
    e200_filer_pane *p = &a->pane[a->remote_pane];
    if (!on_server(a, p)) return;
    const char *sel = p->sel < p->count && !p->items[p->sel].up ? e200_filer_name(p, p->sel) : "";
    char keep[E200_PATH_MAX];
    snprintf(keep, sizeof keep, "%s", sel);
    server_go(a, a->remote_pane, p->rel, keep[0] ? keep : NULL, false);
}

/* Rename or Create Dir on the server: its answer, once it has come. True
 * if it ended. */
static bool pend_tick(e200_filer_app *a)
{
    if (!a->pend) return false;
    if (!a->remote || a->remote_pane < 0) {
        a->pend = 0;
        return true;
    }
    const e200_fs *fs = a->pane[a->remote_pane].fs;
    e200_fs_err err = a->pend == 1 ? fs->rename(fs->ctx, a->pend_a, a->pend_b)
                                   : fs->mkdir(fs->ctx, a->pend_a);
    if (err == E200_FS_AGAIN) return false;
    int kind = a->pend;
    a->pend = 0;
    if (err != E200_FS_OK) {
        if (a->mode == E200_FILER_MAIN)
            fs_error(a, kind == 2 && err == E200_FS_EXISTS ? E200_FS_EXISTS : err,
                     base_of(kind == 1 ? a->pend_b : a->pend_a));
        else
            set_msg(a, e200_fs_err_text(err));
        return true;
    }
    e200_filer_pane *p = &a->pane[a->remote_pane];
    server_go(a, a->remote_pane, p->rel, a->pend_select[0] ? a->pend_select : NULL, false);
    return true;
}

/* ---- Connect ---- */

static void open_connect(e200_filer_app *a)
{
    if (!a->aliases) a->aliases = calloc(1, sizeof *a->aliases);
    if (!a->aliases) {
        fs_error(a, E200_FS_NO_MEMORY, NULL);
        return;
    }
    /* Read again each time, as the terminal does. */
    if (!e200_ssh_aliases_load(a->aliases, a->ssh_config))
        a->aliases->count = 0;
    a->conn_sel = -1;
    a->conn_top = 0;
    a->conn_msg[0] = '\0';
    for (int i = 0; i < a->aliases->count; i++)
        if (strcmp(a->aliases->items[i].alias, a->conn_text) == 0) a->conn_sel = i;
    a->connect_pane = a->active;
    a->mode = E200_FILER_CONNECT;
}

static void do_connect(e200_filer_app *a)
{
    const char *text = a->conn_text;
    while (*text == ' ') text++;
    if (!*text) {
        snprintf(a->conn_msg, sizeof a->conn_msg, "Type or choose a host");
        return;
    }
    e200_ssh_target t;
    char key[E200_PATH_MAX];
    switch (e200_ssh_resolve(a->aliases, text, a->ssh_key[0] ? a->ssh_key : NULL, &t, key,
                             sizeof key)) {
    case E200_SSH_RESOLVED: break;
    case E200_SSH_PROXY: snprintf(a->conn_msg, sizeof a->conn_msg, "Needs a proxy"); return;
    default: snprintf(a->conn_msg, sizeof a->conn_msg, "Need user@host"); return;
    }
    char name[E200_REMOTE_NAME_MAX];
    bool alias = false;
    for (int i = 0; i < a->aliases->count && !alias; i++)
        alias = strcmp(a->aliases->items[i].alias, t.host) == 0 ||
                strcmp(a->aliases->items[i].alias, text) == 0;
    if (alias)
        snprintf(name, sizeof name, "%.*s", (int)sizeof name - 1, text);
    else
        e200_ssh_target_text(&t, name, sizeof name);
    a->remote = e200_remote_new(a->ssh_ops, &t, key, a->known_hosts, name);
    if (!a->remote) {
        snprintf(a->conn_msg, sizeof a->conn_msg, "Out of memory");
        return;
    }
    a->remote_pane = -1;
    a->remote_rel_known = false;
    a->answered = false;
    a->mode = E200_FILER_MAIN;
}

static void connect_key(e200_filer_app *a, const e200_key_event *ev)
{
    int n = a->aliases ? a->aliases->count : 0;
    bool plain = is_plain(ev);
    a->conn_msg[0] = '\0';
    switch (ev->key) {
    case E200_KEY_ESC: a->mode = E200_FILER_MAIN; return;
    case E200_KEY_F9:
        if (plain) a->mode = E200_FILER_MAIN;
        return;
    case E200_KEY_ENTER: do_connect(a); return;
    case E200_KEY_F10:
        if (plain) do_connect(a);
        return;
    case E200_KEY_F1:
        if (plain) open_help(a, "connect");
        return;
    case E200_KEY_UP:
    case E200_KEY_DOWN:
        if (n == 0) return;
        if (ev->key == E200_KEY_DOWN)
            a->conn_sel = a->conn_sel < 0 ? 0 : a->conn_sel + 1 < n ? a->conn_sel + 1 : n - 1;
        else
            a->conn_sel = a->conn_sel <= 0 ? 0 : a->conn_sel - 1;
        snprintf(a->conn_text, sizeof a->conn_text, "%s", a->aliases->items[a->conn_sel].alias);
        return;
    case E200_KEY_BACKSPACE: {
        size_t len = strlen(a->conn_text);
        while (len && (a->conn_text[len - 1] & 0xC0) == 0x80) len--;
        if (len) len--;
        a->conn_text[len] = '\0';
        a->conn_sel = -1;
        return;
    }
    case E200_KEY_CHAR:
        if ((ev->mods & E200_MOD_CTRL) && (ev->ch == 'u' || ev->ch == 'U')) {
            a->conn_text[0] = '\0';
            a->conn_sel = -1;
        } else if (plain && ev->ch > ' ' && ev->ch < 0x7F) {
            size_t len = strlen(a->conn_text);
            if (len + 1 < sizeof a->conn_text) {
                a->conn_text[len] = (char)ev->ch;
                a->conn_text[len + 1] = '\0';
            }
            a->conn_sel = -1;
        }
        return;
    default: return;
    }
}

/* ---- The connection's questions ---- */

static void ask_host_key(e200_filer_app *a)
{
    char type[E200_SSH_TYPE_MAX], fp[E200_SSH_FP_MAX];
    e200_ssh_host_key(e200_remote_ssh(a->remote), type, fp);
    snprintf(a->line[0], sizeof a->line[0], "%.40s has a new %.31s key:",
             e200_remote_name(a->remote), type);
    snprintf(a->line[1], sizeof a->line[1], "%s", fp);
    dlg_begin(a, "Host Key", D_HOSTKEY, B_YES);
    dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_TEXT, a->line[1], E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_TEXT, "Trust it and connect?", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_BUTTON, "&No", E200_KEY_NONE, B_NO);
    dlg_add(a, E200_DLG_BUTTON, "&Yes", E200_KEY_NONE, B_YES);
    dlg_open(a);
    a->dlg.focus = 4;
}

static void ask_secret(e200_filer_app *a, bool passphrase)
{
    snprintf(a->line[0], sizeof a->line[0], "%.60s", e200_remote_name(a->remote));
    dlg_begin(a, passphrase ? "Key Passphrase" : "Password", D_SECRET, B_OK);
    dlg_add(a, E200_DLG_FIELD, passphrase ? "&Passphrase" : "&Password", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
    ok_cancel(a);
    dlg_open(a);
    a->dlg.secret[0] = true;
}

/* The answer to a question; the dialog has closed. */
static void answer(e200_filer_app *a, int kind, int cmd)
{
    e200_ssh *ssh = e200_remote_ssh(a->remote);
    /* What changes after this is the connection moving on. */
    e200_ssh_take_change(ssh);
    a->answered = true;
    if (kind == D_HOSTKEY) {
        e200_ssh_answer_host(ssh, cmd == B_YES);
    } else {
        e200_ssh_answer_secret(ssh, cmd == B_OK ? e200_dialog_text(&a->dlg, 0) : NULL);
        e200_dialog_wipe(&a->dlg);
    }
}

/* Follow the connection: its questions, its readings, its end. True if
 * the screen changed. */
static bool remote_tick(e200_filer_app *a)
{
    if (!a->remote) return false;
    bool changed = e200_remote_tick(a->remote);
    e200_ssh_error err;
    e200_remote_state st = e200_remote_state_of(a->remote, &err);
    bool asking = st == E200_REMOTE_ASK_HOST || st == E200_REMOTE_ASK_PASSWORD ||
                  st == E200_REMOTE_ASK_PASSPHRASE;
    bool question_shown = a->mode == E200_FILER_DIALOG &&
                          (a->dlg_kind == D_HOSTKEY || a->dlg_kind == D_SECRET);
    if (!asking) {
        a->answered = false;
        if (question_shown) {
            /* Answered elsewhere (the terminal on the same connection). */
            e200_dialog_wipe(&a->dlg);
            a->dlg_kind = D_NONE;
            a->mode = E200_FILER_MAIN;
            changed = true;
        }
    } else if (!question_shown && a->mode == E200_FILER_MAIN &&
               (!a->answered || e200_ssh_take_change(e200_remote_ssh(a->remote)))) {
        a->answered = false;
        if (st == E200_REMOTE_ASK_HOST)
            ask_host_key(a);
        else
            ask_secret(a, st == E200_REMOTE_ASK_PASSPHRASE);
        changed = true;
    }
    if (st == E200_REMOTE_FAILED) {
        bool was_in = a->remote_pane >= 0 || e200_remote_home(a->remote)[0];
        char name[E200_REMOTE_NAME_MAX];
        snprintf(name, sizeof name, "%s", e200_remote_name(a->remote));
        disconnect(a);
        if (a->mode == E200_FILER_MAIN || a->mode == E200_FILER_DIALOG) {
            if (err == E200_SSH_ERR_HOST_CHANGED)
                error_box(a, "THE HOST KEY HAS CHANGED: not connecting", name);
            else if (err != E200_SSH_ERR_CANCELLED)
                error_box(a, was_in && err == E200_SSH_ERR_BROKEN ? "Connection lost"
                                                                   : ssh_error_text(err),
                          name);
        } else {
            set_msg(a, ssh_error_text(err));
        }
        return true;
    }
    if (st == E200_REMOTE_READY && !a->rn_connected && a->rn) {
        /* Notes saved while not connected go now. */
        e200_rnote_connected(a->rn, e200_remote_name(a->remote));
        a->rn_connected = true;
    }
    if (st == E200_REMOTE_READY && a->connect_pane >= 0) {
        int i = a->connect_pane;
        a->connect_pane = -1;
        to_server(a, i);
        changed = true;
    }
    e200_fs_err rerr;
    const char *dir;
    if (e200_remote_read_done(a->remote, &rerr, &dir)) {
        server_arrived(a, rerr, dir);
        changed = true;
    }
    return changed;
}

/* The status row's word on the connection, or NULL. */
static const char *remote_status(const e200_filer_app *a, char *buf, size_t cap)
{
    if (!a->remote) return NULL;
    const char *name = e200_remote_name(a->remote);
    switch (e200_remote_state_of(a->remote, NULL)) {
    case E200_REMOTE_READY:
        /* The host's name is in the window's title. */
        snprintf(buf, cap, "%s", e200_remote_reading(a->remote) ? "Reading..." : "Connected");
        break;
    case E200_REMOTE_FAILED: return NULL;
    default: snprintf(buf, cap, "Connecting: %s", name); break;
    }
    return buf;
}

/* F6: this window between the card and the server. */
static void local_remote_key(e200_filer_app *a)
{
    if (!a->remote) {
        open_connect(a);
        return;
    }
    if (on_server(a, cur(a))) {
        to_card(a, a->active);
        return;
    }
    if (e200_remote_state_of(a->remote, NULL) != E200_REMOTE_READY) {
        set_msg(a, "Not connected yet");
        a->connect_pane = a->active;
        return;
    }
    to_server(a, a->active);
}


/* F7: two windows and one; on a narrow screen, the other window. */
static void split_key(e200_filer_app *a)
{
    if (a->narrow)
        a->active = 1 - a->active;
    else
        a->split = !a->split;
}

/* Sync: the other window lists the directory chosen in the tree. */
static void sync_follow(e200_filer_app *a)
{
    if (!a->sync) return;
    e200_filer_pane *t = &a->pane[a->sync_pane], *l = &a->pane[1 - a->sync_pane];
    if (!t->tree) {
        a->sync = false;
        return;
    }
    char rel[E200_PATH_MAX];
    if (!e200_filer_entry_rel(t, t->sel, rel, sizeof rel)) return;
    if (on_server(a, l) || on_server(a, t)) {
        a->sync = false;
        return;
    }
    if (l->tree) l->tree = false;
    else if (strcmp(l->rel, rel) == 0) return;
    e200_filer_go(l, &a->opts, rel, NULL);
}

static void set_sync(e200_filer_app *a, bool on)
{
    if (on && !cur(a)->tree) return;
    a->sync = on;
    if (on) {
        a->sync_pane = a->active;
        if (!a->narrow) a->split = true;
        sync_follow(a);
    }
}

/* F9: the window between the File List and the Directory Tree. */
static void set_tree(e200_filer_app *a, bool on)
{
    e200_filer_pane *p = cur(a);
    if (p->tree == on || a->sync) return;
    char first[E200_PATH_MAX] = "";
    if (p->sel < p->count && !p->items[p->sel].up) {
        snprintf(first, sizeof first, "%s", e200_filer_name(p, p->sel));
        char *slash = strchr(first, '/');
        if (slash) *slash = '\0'; /* from a tree: the directory at its top */
    }
    p->tree = on;
    p->top = 0;
    e200_filer_read(p, &a->opts, first);
}

/* Backup: the From line, the target, what to include. */
static void open_backup(e200_filer_app *a)
{
    char shown[E200_PATH_MAX];
    e200_filer_shown_path(cur(a), shown, sizeof shown);
    snprintf(a->line[0], sizeof a->line[0], "From: %.100s", shown);
    dlg_begin(a, "Backup Files", D_BACKUP, B_OK);
    dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_FIELD, "&To", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_RADIO, "&All directories and files", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_RADIO, "&Files only", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_CHECK, "&Modified files only", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_CHECK, "&Overwrite existing files", E200_KEY_NONE, 0);
    ok_cancel(a);
    dlg_open(a);
    a->dlg.checked[2] = true;
    e200_filer_shown_path(other(a), shown, sizeof shown);
    e200_dialog_set_text(&a->dlg, 1, shown);
    a->dlg.focus = 1;
}

typedef struct {
    char *b;
    size_t n, cap;
    const char *dir;
    bool files_only;
    bool failed;
} backup_list;

static bool on_backup_entry(void *arg, const char *name, const e200_fs_info *info)
{
    backup_list *l = arg;
    size_t nl = strlen(name), pl = strlen(E200_FILER_PART);
    if (name[0] == '.' && nl > pl && strcmp(name + nl - pl, E200_FILER_PART) == 0) return true;
    if (e200_safe_leftover(name)) return true;
    if (info->kind == E200_FS_DIR ? l->files_only : info->kind != E200_FS_FILE) return true;
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 16;
        char *nb = realloc(l->b, cap * E200_PATH_MAX);
        if (!nb) {
            l->failed = true;
            return false;
        }
        l->b = nb;
        l->cap = cap;
    }
    if (e200_path_join(l->b + l->n * E200_PATH_MAX, E200_PATH_MAX, l->dir, name)) l->n++;
    return true;
}

/* Backup into `target` (full, a directory): everything the window's
 * directory holds, hidden names too, as the options say. */
static void start_backup(e200_filer_app *a, const char *target)
{
    char from[E200_PATH_MAX];
    if (!e200_filer_path(cur(a), -1, from, sizeof from)) return;
    backup_list l = {NULL, 0, 0, from, a->backup_files_only, false};
    const e200_fs *fs = cur(a)->fs;
    e200_fs_err err = fs->list(fs->ctx, from, on_backup_entry, &l);
    if (l.failed) err = E200_FS_NO_MEMORY;
    if (err != E200_FS_OK) {
        free(l.b);
        fs_error(a, err, NULL);
        return;
    }
    char *b = l.b ? l.b : malloc(1);
    bool to_server = on_server(a, other(a));
    a->job_dst = to_server ? other(a)->fs : &e200_fs_local;
    start_job_on(a, E200_FSJOB_COPY, b, l.n, target, false);
    if (!a->job) return;
    e200_fsjob_options(a->job, a->backup_unchanged, a->backup_overwrite);
    /* On the server the target is made by the job, if it is not there. */
    if (to_server) e200_fsjob_make_target(a->job);
    a->job_backup = true;
}

static void backup_to(e200_filer_app *a, const char *typed)
{
    char rel[E200_PATH_MAX], full[E200_PATH_MAX], from[E200_PATH_MAX];
    while (*typed == ' ') typed++;
    if (!typed[0]) {
        error_box(a, "Type where to back up to", NULL);
        return;
    }
    bool server = on_server(a, cur(a)) || on_server(a, other(a));
    const e200_filer_pane *base = server ? other(a) : cur(a);
    if (on_server(a, other(a))) {
        if (!e200_filer_resolve(base->rel, typed, rel, sizeof rel)) {
            error_box(a, "Not a place on the server", typed);
            return;
        }
        if (!slash_path(rel, full, sizeof full)) {
            error_box(a, "Bad name", typed);
            return;
        }
        start_backup(a, full);
        return;
    }
    if (!e200_filer_resolve(base->rel, typed, rel, sizeof rel) ||
        !(rel[0] ? e200_path_join(full, sizeof full, a->root, rel)
                 : (snprintf(full, sizeof full, "%s", a->root) > 0)) ||
        !e200_filer_path(cur(a), -1, from, sizeof from)) {
        error_box(a, "Not on the card", typed);
        return;
    }
    size_t fl = strlen(from);
    if (!server && (strcmp(full, from) == 0 || (strncmp(full, from, fl) == 0 && full[fl] == '/') ||
        (fl == 1 && from[0] == '/'))) {
        error_box(a, "Cannot back up into itself", typed);
        return;
    }
    e200_fs_info info;
    e200_fs_err err = e200_fs_local.stat(NULL, full, &info);
    if (err == E200_FS_OK && info.kind == E200_FS_DIR) {
        start_backup(a, full);
    } else if (err == E200_FS_OK) {
        error_box(a, "Not a directory", typed);
    } else if (err != E200_FS_MISSING) {
        fs_error(a, err, typed);
    } else {
        snprintf(a->job_target, sizeof a->job_target, "%s", full);
        a->make_for_backup = true;
        snprintf(a->line[0], sizeof a->line[0], "/%.90s does not exist.", rel);
        dlg_begin(a, "Create Destination", D_MAKE_DIR, B_YES);
        dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
        dlg_add(a, E200_DLG_TEXT, "Create it?", E200_KEY_NONE, 0);
        dlg_add(a, E200_DLG_BUTTON, "&Yes", E200_KEY_F3, B_YES);
        dlg_add(a, E200_DLG_BUTTON, "&No", E200_KEY_F6, B_NO);
        dlg_open(a);
    }
}

static void open_search(e200_filer_app *a)
{
    e200_filer_pane *p = cur(a);
    char shown[E200_PATH_MAX];
    if (p->tree && p->sel < p->count && !p->items[p->sel].up) {
        char rel[E200_PATH_MAX];
        e200_filer_entry_rel(p, p->sel, rel, sizeof rel);
        snprintf(shown, sizeof shown, "/%.510s", rel);
    } else {
        e200_filer_shown_path(p, shown, sizeof shown);
    }
    snprintf(a->line[0], sizeof a->line[0], "Directory: %.100s", shown);
    snprintf(a->search_shown, sizeof a->search_shown, "%s", shown);
    dlg_begin(a, "Text Search", D_SEARCH, B_OK);
    dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_FIELD, "Search &For", E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_FIELD, "In &Files", E200_KEY_NONE, 0);
    ok_cancel(a);
    dlg_open(a);
    e200_dialog_set_text(&a->dlg, 1, a->search_text);
    e200_dialog_set_text(&a->dlg, 2, a->search_files[0] ? a->search_files : "*");
    a->dlg.focus = 1;
}

static void info_box(e200_filer_app *a, const char *text)
{
    snprintf(a->line[0], sizeof a->line[0], "%s", text);
    dlg_begin(a, "Information", D_INFO, B_OK);
    dlg_add(a, E200_DLG_TEXT, a->line[0], E200_KEY_NONE, 0);
    dlg_add(a, E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK);
    dlg_open(a);
}

/* Text Search with what the box says, in search_shown. */
static void start_search(e200_filer_app *a, const char *text, const char *files)
{
    snprintf(a->search_text, sizeof a->search_text, "%s", text);
    while (*files == ' ') files++;
    snprintf(a->search_files, sizeof a->search_files, "%.63s", files[0] ? files : "*");
    if (!a->search_text[0]) return;
    char rel[E200_PATH_MAX];
    if (!e200_filer_resolve("", a->search_shown, rel, sizeof rel) ||
        !(rel[0] ? e200_path_join(a->search_dir, sizeof a->search_dir, a->root, rel)
                 : (snprintf(a->search_dir, sizeof a->search_dir, "%s", a->root) > 0)))
        return;
    search_end(a);
    a->search = e200_filer_search_new(&e200_fs_local, a->search_dir, a->search_text,
                                      a->search_files, a->opts.hidden);
    if (!a->search) {
        fs_error(a, E200_FS_NO_MEMORY, NULL);
        return;
    }
    a->res_sel = a->res_top = 0;
    a->job_drawn_ms = 0;
    a->job_start_ms = mono_ms();
    a->mode = E200_FILER_SEARCH;
}

/* The search has ended (or was stopped): its results, or a word that
 * nothing was found. */
static void search_finish(e200_filer_app *a)
{
    size_t total = 0;
    size_t done = e200_filer_search_done(a->search, &total, NULL);
    TRACE("[e200-filer] search: %zu of %zu files, %zu found, %lld ms\n", done, total,
          e200_filer_search_hits(a->search), mono_ms() - a->job_start_ms);
    if (e200_filer_search_hits(a->search) == 0) {
        search_end(a);
        a->mode = E200_FILER_MAIN;
        info_box(a, "No matching text string found");
        return;
    }
    a->mode = E200_FILER_RESULTS;
}

/* Keys in the results: choose, F8 View, Enter, Esc or F10 close with the
 * file chosen in the window when it shows that directory. */
static void results_key(e200_filer_app *a, const e200_key_event *ev)
{
    size_t n = e200_filer_search_hits(a->search);
    switch (ev->key) {
    case E200_KEY_UP:
        if (a->res_sel > 0) a->res_sel--;
        break;
    case E200_KEY_DOWN:
        if (a->res_sel + 1 < n) a->res_sel++;
        break;
    case E200_KEY_HOME: a->res_sel = 0; break;
    case E200_KEY_END: a->res_sel = n ? n - 1 : 0; break;
    case E200_KEY_F8: {
        char path[E200_PATH_MAX];
        const char *name = e200_filer_search_hit(a->search, a->res_sel);
        if (e200_path_join(path, sizeof path, a->search_dir, name)) {
            a->view_from_results = true;
            open_view_path(a, path, name);
        }
        break;
    }
    case E200_KEY_ENTER:
    case E200_KEY_ESC:
    case E200_KEY_F9:
    case E200_KEY_F10: {
        e200_filer_pane *p = cur(a);
        char shown[E200_PATH_MAX];
        e200_filer_shown_path(p, shown, sizeof shown);
        if (!p->tree && strcmp(shown, a->search_shown) == 0)
            e200_filer_read(p, &a->opts, e200_filer_search_hit(a->search, a->res_sel));
        search_end(a);
        a->mode = E200_FILER_MAIN;
        break;
    }
    default: break;
    }
}

static e200_host_result run_cmd(e200_filer_app *a, int cmd)
{
    if (refused(a, cmd)) return E200_HOST_STAY;
    switch (cmd) {
    case FC_LOCAL:
        if (on_server(a, cur(a))) local_remote_key(a);
        break;
    case FC_REMOTE:
        if (!on_server(a, cur(a))) local_remote_key(a);
        break;
    case FC_CONNECT:
        if (!a->remote) open_connect(a);
        break;
    case FC_DISCONNECT:
        if (a->remote) {
            disconnect(a);
            set_msg(a, "Disconnected");
        }
        break;
    case FC_COPY: open_copy(a, E200_FSJOB_COPY); break;
    case FC_MOVE: open_copy(a, E200_FSJOB_MOVE); break;
    case FC_DELETE: open_delete(a); break;
    case FC_RENAME: open_rename(a); break;
    case FC_CREATE: open_field(a, D_CREATE, "Create Directory", "&Name", ""); break;
    case FC_EXIT: a->mode = E200_FILER_MAIN; return E200_HOST_EXIT;
    case FC_SPLIT:
        if (!a->narrow) a->split = true;
        break;
    case FC_FULL:
        if (!a->narrow) a->split = false;
        break;
    case FC_LIST: set_tree(a, false); break;
    case FC_TREE: set_tree(a, true); break;
    case FC_SYNC: set_sync(a, true); break;
    case FC_UNSYNC: a->sync = false; break;
    case FC_BACKUP: open_backup(a); break;
    case FC_SEARCH: open_search(a); break;
    case FC_VIEW:
        if (!cur(a)->tree) open_view(a);
        break;
    case FC_HIDDEN:
        a->opts.hidden = !a->opts.hidden;
        refresh(a);
        break;
    case FC_FILTER: open_field(a, D_FILTER, "Filter", "&Show only", a->opts.filter); break;
    case FC_SORT: open_sort(a); break;
    case FC_GOTO: {
        char shown[E200_PATH_MAX];
        e200_filer_shown_path(cur(a), shown, sizeof shown);
        open_field(a, D_GOTO, "Goto", "&Goto", shown);
        break;
    }
    case FC_TAG_ALL: e200_filer_tag_all(cur(a), true); break;
    case FC_UNTAG_ALL: e200_filer_tag_all(cur(a), false); break;
    case FC_HELP: open_help(a, NULL); break;
    case FC_HELP_KEYS: open_help(a, "keys"); break;
    case FC_HELP_HELP: open_help(a, "help"); break;
    case FC_ABOUT: open_help(a, "about"); break;
    default: break;
    }
    return E200_HOST_STAY;
}

/* ---- Keys ------------------------------------------------------------------- */

static void dialog_key(e200_filer_app *a, const e200_key_event *ev)
{
    int cmd = e200_dialog_key(&a->dlg, ev);
    if (cmd == 0) return;
    int kind = a->dlg_kind;
    if (kind == D_HOSTKEY || kind == D_SECRET) {
        a->mode = E200_FILER_MAIN;
        a->dlg_kind = D_NONE;
        if (a->remote) answer(a, kind, cmd);
        e200_dialog_wipe(&a->dlg);
        return;
    }
    char text[E200_DLG_TEXT_MAX];
    snprintf(text, sizeof text, "%s", a->spec.count && a->ctl[0].kind == E200_DLG_FIELD
                                          ? e200_dialog_text(&a->dlg, 0)
                                      : kind == D_COPY || kind == D_BACKUP || kind == D_SEARCH
                                          ? e200_dialog_text(&a->dlg, 1)
                                          : "");
    bool for_backup = a->make_for_backup;
    a->make_for_backup = false;
    a->mode = a->job ? E200_FILER_JOB : E200_FILER_MAIN;
    a->dlg_kind = D_NONE;
    if (kind == D_REPLACE) {
        a->job_asked = false;
        e200_fsjob_answer(a->job, cmd == B_YES   ? E200_FSJOB_YES
                                  : cmd == B_ALL ? E200_FSJOB_ALL
                                  : cmd == B_NO  ? E200_FSJOB_NO
                                                 : E200_FSJOB_CANCEL);
        if (e200_fsjob_state_of(a->job) == E200_FSJOB_CANCELLED) job_finish(a);
        return;
    }
    if (cmd == E200_DLG_CANCEL || cmd == B_NO) return;
    switch (kind) {
    case D_COPY: copy_to(a, text); break;
    case D_MAKE_DIR: {
        e200_fs_err err = e200_fs_make_dirs(&e200_fs_local, a->job_target);
        if (err != E200_FS_OK)
            fs_error(a, err, base_of(a->job_target));
        else if (for_backup)
            start_backup(a, a->job_target);
        else
            start_job(a, a->job_kind, a->job_target, false);
        break;
    }
    case D_BACKUP:
        a->backup_files_only = a->dlg.checked[3];
        a->backup_unchanged = a->dlg.checked[4];
        a->backup_overwrite = a->dlg.checked[5];
        backup_to(a, text);
        break;
    case D_SEARCH: start_search(a, text, e200_dialog_text(&a->dlg, 2)); break;
    case D_DELETE: start_job(a, E200_FSJOB_DELETE, NULL, false); break;
    case D_RENAME: do_rename(a, text); break;
    case D_CREATE: do_create(a, text); break;
    case D_FILTER: set_filter(a, text); break;
    case D_GOTO: do_goto(a, text); break;
    case D_SORT:
        for (int i = 0; i < 4; i++)
            if (a->dlg.checked[i]) a->opts.sort = (e200_filer_sort)i;
        a->opts.descending = a->dlg.checked[4];
        refresh(a);
        break;
    default: break;
    }
}

static void move_sel(e200_filer_pane *p, long delta)
{
    if (p->count == 0) return;
    long s = (long)p->sel + delta;
    if (s < 0) s = 0;
    if (s >= (long)p->count) s = (long)p->count - 1;
    p->sel = (size_t)s;
}

/* Enter on a note on the server: its copy on the card, fetched first if
 * the server's is newer, opens in the editor from the tick (rnote.h). */
static void open_server_note(e200_filer_app *a, e200_filer_pane *p, const char *name)
{
    if (!a->host || !a->rn || !e200_path_is_note(name)) {
        set_msg(a, "Only notes open from the server");
        return;
    }
    char rpath[E200_PATH_MAX];
    if (a->job || a->pend || !e200_filer_path(p, (long)p->sel, rpath, sizeof rpath) ||
        !e200_rnote_fetch(a->rn, e200_remote_name(a->remote), rpath)) {
        set_msg(a, "Busy");
        return;
    }
    set_msg(a, "Opening...");
}

static void enter(e200_filer_app *a)
{
    e200_filer_pane *p = cur(a);
    if (p->sel >= p->count) return;
    const e200_filer_entry *e = &p->items[p->sel];
    if (e->up) {
        pane_up(a, p);
        return;
    }
    const char *name = e200_filer_name(p, p->sel);
    if (e->info.kind == E200_FS_DIR) {
        char rel[E200_PATH_MAX];
        e200_fs_err err = e200_filer_entry_rel(p, p->sel, rel, sizeof rel)
                              ? pane_go(a, p, rel, NULL)
                              : E200_FS_BAD_NAME;
        if (err != E200_FS_OK) fs_error(a, err, name);
        return;
    }
    if (on_server(a, p)) {
        open_server_note(a, p, name);
        return;
    }
    if (a->host && e200_path_is_note(name)) {
        char path[E200_PATH_MAX];
        if (e200_filer_path(p, (long)p->sel, path, sizeof path) &&
            e200_host_open_file(a->host, path))
            return;
        error_box(a, "Notes cannot open", name);
        return;
    }
    open_view(a);
}

/* A letter typed: the next name that starts with what has been typed. */
static void seek_key(e200_filer_app *a, uint32_t ch)
{
    char u[4];
    int n = e200_utf8_encode(ch, u);
    if (n <= 0) return;
    e200_filer_pane *p = cur(a);
    if (a->typed_len + (size_t)n < sizeof a->typed) {
        memcpy(a->typed + a->typed_len, u, (size_t)n);
        a->typed_len += (size_t)n;
        a->typed[a->typed_len] = '\0';
        if (e200_filer_seek(p, a->typed, p->sel)) return;
    }
    /* Start again from this letter, after the entry chosen. */
    memcpy(a->typed, u, (size_t)n);
    a->typed_len = (size_t)n;
    a->typed[n] = '\0';
    if (!e200_filer_seek(p, a->typed, p->sel + 1)) {
        a->typed_len = 0;
        a->typed[0] = '\0';
    }
}

static e200_host_result main_key(e200_filer_app *a, const e200_key_event *ev)
{
    e200_filer_pane *p = cur(a);
    bool plain = is_plain(ev);
    long page = a->rows > 1 ? a->rows - 1 : 1;
    bool keep_typed = false;
    switch (ev->key) {
    case E200_KEY_CHAR:
        if ((ev->mods & E200_MOD_ALT) && !(ev->mods & E200_MOD_CTRL)) {
            e200_menu_bar bar = filer_bar(a);
            if (e200_menu_open_letter(&bar, &a->menu, ev->ch)) a->mode = E200_FILER_MENU;
        } else if (plain && ev->ch == ' ') {
            if (p->tree) break; /* a tree's entries are not tagged */
            if (p->sel < p->count) e200_filer_tag(p, p->sel, !p->items[p->sel].tagged);
            move_sel(p, 1);
        } else if (plain) {
            seek_key(a, ev->ch);
            keep_typed = true;
        }
        break;
    case E200_KEY_UP: move_sel(p, -1); break;
    case E200_KEY_DOWN: move_sel(p, 1); break;
    case E200_KEY_PAGE_UP: move_sel(p, -page); break;
    case E200_KEY_PAGE_DOWN: move_sel(p, page); break;
    case E200_KEY_HOME: p->sel = 0; break;
    case E200_KEY_END: move_sel(p, (long)p->count); break;
    case E200_KEY_ENTER: enter(a); break;
    case E200_KEY_ESC: pane_up(a, p); break;
    case E200_KEY_BACKSPACE:
        if (a->typed_len) {
            /* Take back the last character typed. */
            while (a->typed_len && (a->typed[a->typed_len - 1] & 0xC0) == 0x80) a->typed_len--;
            if (a->typed_len) a->typed_len--;
            a->typed[a->typed_len] = '\0';
            keep_typed = true;
        } else {
            pane_up(a, p);
        }
        break;
    case E200_KEY_LEFT:
    case E200_KEY_RIGHT:
    case E200_KEY_TAB: a->active = 1 - a->active; break;
    case E200_KEY_DELETE:
        if (!refused(a, FC_DELETE)) open_delete(a);
        break;
    case E200_KEY_MENU:
        e200_menu_open(&a->menu);
        a->mode = E200_FILER_MENU;
        break;
    case E200_KEY_F1:
        if (plain) open_help(a, NULL);
        break;
    case E200_KEY_F2:
        if (plain) run_cmd(a, FC_COPY);
        break;
    case E200_KEY_F3:
        if (plain) run_cmd(a, FC_MOVE);
        break;
    case E200_KEY_F4:
        if (plain) run_cmd(a, FC_FILTER);
        break;
    case E200_KEY_F5:
        if (plain) run_cmd(a, FC_GOTO);
        break;
    case E200_KEY_F6:
        if (plain) local_remote_key(a);
        break;
    case E200_KEY_F7:
        if (plain) split_key(a);
        break;
    case E200_KEY_F8:
        if (!plain) break;
        if (a->sync)
            a->sync = false;
        else if (p->tree)
            run_cmd(a, FC_SYNC);
        else
            run_cmd(a, FC_VIEW);
        break;
    case E200_KEY_F9:
        if (plain && !a->sync) run_cmd(a, p->tree ? FC_LIST : FC_TREE);
        break;
    case E200_KEY_F10:
        if (plain) run_cmd(a, a->remote ? FC_DISCONNECT : FC_CONNECT);
        break;
    default: break;
    }
    if (a->mode == E200_FILER_MAIN) sync_follow(a);
    if (!keep_typed) {
        a->typed_len = 0;
        a->typed[0] = '\0';
    }
    return E200_HOST_STAY;
}

static e200_host_result key(void *self, const e200_key_event *ev)
{
    e200_filer_app *a = self;
    if (ev->key == E200_KEY_QUIT ||
        (ev->key == E200_KEY_CHAR && (ev->mods & E200_MOD_CTRL) && !(ev->mods & E200_MOD_ALT) &&
         (ev->ch == 'q' || ev->ch == 'Q'))) {
        if (a->job) {
            e200_fsjob_cancel(a->job);
            job_end(a);
            refresh(a);
        }
        view_close(a);
        search_end(a);
        a->mode = E200_FILER_MAIN;
        return E200_HOST_EXIT;
    }
    a->msg[0] = '\0';
    switch (a->mode) {
    case E200_FILER_HELP:
        if (!e200_help_key(&a->help, ev)) a->mode = E200_FILER_MAIN;
        return E200_HOST_STAY;
    case E200_FILER_DIALOG: dialog_key(a, ev); return E200_HOST_STAY;
    case E200_FILER_VIEW: view_key(a, ev); return E200_HOST_STAY;
    case E200_FILER_MENU: {
        e200_menu_bar bar = filer_bar(a);
        int cmd = e200_menu_key(&bar, &a->menu, ev);
        if (!a->menu.open) a->mode = E200_FILER_MAIN;
        return cmd ? run_cmd(a, cmd) : E200_HOST_STAY;
    }
    case E200_FILER_SEARCH:
        if (ev->key == E200_KEY_ESC || (ev->key == E200_KEY_F9 && is_plain(ev))) search_finish(a);
        return E200_HOST_STAY;
    case E200_FILER_RESULTS: results_key(a, ev); return E200_HOST_STAY;
    case E200_FILER_CONNECT: connect_key(a, ev); return E200_HOST_STAY;
    case E200_FILER_JOB:
        if (ev->key == E200_KEY_ESC || (ev->key == E200_KEY_F9 && is_plain(ev))) {
            e200_fsjob_cancel(a->job);
            job_finish(a);
        }
        return E200_HOST_STAY;
    default: return main_key(a, ev);
    }
}

/* ---- Drawing ---------------------------------------------------------------- */

/* `cp` if the font draws it in one cell, else `fallback`. */
static const char *glyph_or(const e200_font *font, uint32_t cp, const char *utf8,
                            const char *fallback)
{
    return e200_font_cells(font, cp) == 1 ? utf8 : fallback;
}

static void put_right(const e200_grid *g, int right, int row, const char *text, unsigned attrs)
{
    int w = e200_text_cells(g->font, text);
    e200_grid_put(g, right - w + 1, row, text, w, attrs);
}

static void entry_time(int64_t t, char *date, size_t dcap, char *hm, size_t hcap)
{
    time_t tt = (time_t)t;
    struct tm tm;
    if (t <= 0 || !localtime_r(&tt, &tm)) {
        snprintf(date, dcap, "--------");
        snprintf(hm, hcap, "--:--");
        return;
    }
    snprintf(date, dcap, "%02d-%02d-%02d", tm.tm_year % 100, tm.tm_mon + 1, tm.tm_mday);
    snprintf(hm, hcap, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

/* One window: its title row and `rows` rows of entries. */
/* True if entry i of the window on the server is a note whose copy waits
 * to be sent. */
static bool unsent_here(e200_filer_app *a, const e200_filer_pane *p, size_t i)
{
    char rpath[E200_PATH_MAX], copy[E200_PATH_MAX];
    return a->rn && e200_filer_path(p, (long)i, rpath, sizeof rpath) &&
           e200_rnote_copy_path(a->root, e200_remote_name(a->remote), rpath, copy, sizeof copy) &&
           e200_rnote_queued(a->rn, copy);
}

static void draw_pane(e200_filer_app *a, const e200_grid *g, int idx, int col, int row, int cols,
                      int rows)
{
    e200_filer_pane *p = &a->pane[idx];
    bool server = on_server(a, p);
    bool active = idx == a->active;
    const e200_font *font = g->font;

    /* Title: the directory and filter, and the file system. */
    char title[E200_PATH_MAX + E200_FILER_FILTER_MAX + E200_REMOTE_NAME_MAX + 8];
    char shown[E200_PATH_MAX + E200_REMOTE_NAME_MAX + 2];
    if (on_server(a, p)) {
        /* The host before the path, as scp writes it: box:/home/me */
        char path[E200_PATH_MAX];
        e200_filer_shown_path(p, path, sizeof path);
        snprintf(shown, sizeof shown, "%s:%s", e200_remote_name(a->remote), path);
    } else {
        e200_filer_shown_path(p, shown, sizeof shown);
    }
    if (strcmp(a->opts.filter, "*") != 0)
        snprintf(title, sizeof title, " %s  %s", shown, a->opts.filter);
    else
        snprintf(title, sizeof title, " %s", shown);
    char label[16];
    if (a->narrow)
        snprintf(label, sizeof label, "%s %d ", p->fs->label, idx + 1);
    else
        snprintf(label, sizeof label, "%s ", p->fs->label);
    int lw = e200_text_cells(font, label);
    /* A path too long for the row keeps its end, the directory itself:
     * " box:.../notes/old", the host's name kept. */
    int room = cols - lw - 1;
    if (room > 8 && e200_text_cells(font, title) > room) {
        char *path = strchr(title, '/');
        char *colon = strchr(title, ':');
        if (colon && colon < path) path = colon + 1;
        if (path) {
            size_t head = (size_t)(path - title);
            const char *tail = path;
            char cut[sizeof title];
            do {
                tail++;
                while ((*tail & 0xC0) == 0x80) tail++;
                snprintf(cut, sizeof cut, "%.*s...%s", (int)head, title, tail);
            } while (*tail && e200_text_cells(font, cut) > room);
            memcpy(title, cut, sizeof title);
        }
    }
    e200_grid_fill(g, col, row, cols, 1, E200_ATTR_INVERSE);
    if (cols - lw - 1 > 0) e200_grid_put(g, col, row, title, cols - lw - 1, E200_ATTR_INVERSE);
    e200_grid_put(g, col + cols - lw, row, label, lw, E200_ATTR_INVERSE);
    row++;

    /* Columns: a mark, the name, the size, then the date and the time
     * where there is room for a name of 10 cells as well. */
    const int size_w = 11;
    bool has_date = cols >= 1 + 10 + 1 + size_w + 1 + 8;
    bool has_time = cols >= 1 + 10 + 1 + size_w + 1 + 8 + 1 + 5;
    int right_w = size_w + (has_date ? 9 : 0) + (has_time ? 6 : 0);
    int name_w = cols - 1 - right_w - 1;
    if (name_w < 1) name_w = 1;
    const char *mark = glyph_or(font, 0x25C6, "\xE2\x97\x86", "*");
    char up_label[32];
    snprintf(up_label, sizeof up_label, "%sView Up%s",
             glyph_or(font, 0x25B2, "\xE2\x96\xB2", " "),
             glyph_or(font, 0x25B2, "\xE2\x96\xB2", " "));

    if (p->sel >= p->count && p->count) p->sel = p->count - 1;
    if (p->sel < p->top) p->top = p->sel;
    if (rows > 0 && p->sel >= p->top + (size_t)rows) p->top = p->sel - (size_t)rows + 1;
    for (int r = 0; r < rows; r++) {
        size_t i = p->top + (size_t)r;
        if (i >= p->count) break;
        const e200_filer_entry *e = &p->items[i];
        unsigned attrs = active && i == p->sel ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        int y = row + r;
        e200_grid_fill(g, col, y, cols, 1, attrs);
        if (p->tree && !e->up) {
            /* Three cells a level, a line leading to the name. */
            int indent = 3 * e->level;
            if (indent) {
                e200_rect c0 = e200_grid_rect(g, col + 1, y, indent - 1, 1);
                e200_fb_hline(g->fb, c0.x, c0.y + c0.h / 2, c0.w, attrs & E200_ATTR_INVERSE ? 0 : 1);
            }
            int used = e200_grid_put(g, col + 1 + indent, y, e200_filer_base(p, i),
                                     cols - 1 - indent, attrs | E200_ATTR_BOLD);
            if (e->more && col + 1 + indent + used + 3 <= col + cols)
                e200_grid_put(g, col + 1 + indent + used, y, "...", 3, attrs);
            continue;
        }
        if (e->tagged)
            e200_grid_put(g, col, y, mark, 1, attrs);
        else if (server && e->info.kind == E200_FS_FILE && unsent_here(a, p, i))
            e200_grid_put(g, col, y, "^", 1, attrs); /* saved on the card, not sent yet */
        e200_grid_put(g, col + 1, y, e200_filer_name(p, i), name_w,
                      attrs | (e->info.kind == E200_FS_DIR ? E200_ATTR_BOLD : 0u));
        int x = col + 1 + name_w + 1;
        if (e->up) {
            e200_grid_put(g, x, y, up_label, right_w, attrs);
            continue;
        }
        char size[24];
        if (e->info.kind == E200_FS_DIR)
            snprintf(size, sizeof size, e->info.link ? "<LINK>" : "<DIR>");
        else
            e200_filer_thousands(e->info.size, size, sizeof size);
        put_right(g, x + size_w - 1, y, size, attrs);
        x += size_w;
        char date[40], hm[32];
        entry_time(e->info.mtime, date, sizeof date, hm, sizeof hm);
        if (has_date) e200_grid_put(g, x + 1, y, date, 8, attrs);
        if (has_time) e200_grid_put(g, x + 10, y, hm, 5, attrs);
    }
    if (p->count == 0 || (p->count == 1 && p->items[0].up))
        e200_grid_put(g, col + 1, row + (p->count ? 1 : 0), "(empty)", cols - 1, E200_ATTR_DIM);
}

/* The foot row: what the window lists, or what is tagged, and the room
 * left. */
static void draw_foot(e200_filer_app *a, const e200_grid *g, int col, int row, int cols)
{
    e200_filer_pane *p = cur(a);
    e200_filer_counts c;
    bool tagged = e200_filer_tagged(p) > 0;
    e200_filer_count(p, tagged, &c);
    bool tree = p->tree;
    char bytes[32], room[48] = "";
    e200_filer_thousands(c.bytes, bytes, sizeof bytes);
    if (a->free_known && !on_server(a, p)) {
        char n[32];
        e200_filer_thousands(a->free_bytes, n, sizeof n);
        snprintf(room, sizeof room, "Free: %s", n);
    }
    /* The longest form that fits beside the room left, else the shortest
     * alone. */
    char forms[3][96];
    const char *t = tagged ? "Tagged " : "";
    snprintf(forms[0], sizeof forms[0], "%sDirs: %zu  Files: %zu  Bytes: %s", t, c.dirs, c.files,
             bytes);
    snprintf(forms[1], sizeof forms[1], "%s%zu dirs %zu files %s", t, c.dirs, c.files, bytes);
    snprintf(forms[2], sizeof forms[2], "%s%zu+%zu %s", tagged ? "*" : "", c.dirs, c.files, bytes);
    if (tree) {
        snprintf(forms[0], sizeof forms[0], "Directories: %zu%s", c.dirs, p->truncated ? "+" : "");
        snprintf(forms[1], sizeof forms[1], "%zu dirs", c.dirs);
        snprintf(forms[2], sizeof forms[2], "%zu", c.dirs);
    }
    int rw = room[0] ? e200_text_cells(g->font, room) + 1 : 0;
    int k = 0;
    while (k < 3 && e200_text_cells(g->font, forms[k]) + rw > cols) k++;
    if (k == 3) {
        k = 2;
        rw = 0; /* the room left gives way */
    }
    const char *left = forms[k];
    e200_grid_put(g, col, row, left, cols - rw, E200_ATTR_NORMAL);
    if (rw) put_right(g, col + cols - 1, row, room, E200_ATTR_NORMAL);
}

static void draw_view(e200_filer_app *a, const e200_grid *g, const e200_layout *l)
{
    const e200_region r = l->content;
    if (a->view_width != r.cols || a->view_font != g->font) view_layout(a, g->font, r.cols);
    a->rows = r.rows;
    a->content_cols = r.cols;
    a->content_rows = r.rows;
    a->font = g->font;
    char info[32];
    size_t last = a->view_nlines > (size_t)r.rows ? a->view_nlines - (size_t)r.rows : 0;
    if (a->view_top > last) a->view_top = last;
    snprintf(info, sizeof info, a->view_cut ? "File View, first 1 MB" : "File View");
    e200_status_draw(g, l, a->view_name, info);
    static char buf[1024];
    for (int k = 0; k < r.rows; k++) {
        size_t li = a->view_top + (size_t)k;
        if (li >= a->view_nlines) break;
        size_t s = a->view_lines[li];
        size_t e = li + 1 < a->view_nlines ? a->view_lines[li + 1] : a->view_len;
        /* Tabs to blanks, other controls to dots, the line end dropped. */
        size_t n = 0;
        int cells = 0;
        const char *p = a->view + s, *end = a->view + e;
        while (p < end && n + 8 < sizeof buf) {
            const char *q = p;
            uint32_t cp = e200_utf8_next(&p, end);
            if (cp == '\n' || cp == '\r') continue;
            if (cp == '\t') {
                int w = 8 - cells % 8;
                for (int t = 0; t < w; t++) buf[n++] = ' ';
                cells += w;
                continue;
            }
            if (cp < 0x20 || cp == 0x7F) {
                buf[n++] = '.';
                cells++;
                continue;
            }
            memcpy(buf + n, q, (size_t)(p - q));
            n += (size_t)(p - q);
            cells += char_cells(g->font, cp, cells);
        }
        buf[n] = '\0';
        e200_grid_put(g, r.col, r.row + k, buf, r.cols, E200_ATTR_NORMAL);
    }
    static const char *const keys[E200_KEYBAR_MAX_KEYS] = {"", "", "", "", "", "", "", "Close", "", ""};
    e200_keybar_draw(g, l, keys);
}

/* A box after Filer's, centred on the content: a shadow, a frame and a
 * title row; returns the cell of its top left. */
static void box_frame(const e200_grid *g, int col, int row, int bw, int bh, const char *title)
{
    e200_rect box = e200_grid_rect(g, col, row, bw, bh);
    e200_rect cell = e200_grid_rect(g, 0, 0, 1, 1);
    int16_t sx = (int16_t)(cell.w / 2 > 2 ? cell.w / 2 : 2);
    e200_rect right = {(int16_t)(box.x + box.w), (int16_t)(box.y + sx), sx, box.h};
    e200_rect under = {(int16_t)(box.x + sx), (int16_t)(box.y + box.h), box.w, sx};
    e200_fb_fill_rect(g->fb, right, E200_FILL_DITHER);
    e200_fb_fill_rect(g->fb, under, E200_FILL_DITHER);
    e200_grid_fill(g, col, row, bw, bh, E200_ATTR_NORMAL);
    e200_fb_frame_rect(g->fb, box);
    e200_grid_fill(g, col, row, bw, 1, E200_ATTR_INVERSE);
    int tw = e200_text_cells(g->font, title);
    e200_grid_put(g, col + (bw - tw) / 2, row, title, bw, E200_ATTR_INVERSE);
}

/* Text Search at work: the file being read, and how many are done. */
static void draw_search(e200_filer_app *a, const e200_grid *g, const e200_layout *l)
{
    const e200_region r = l->content;
    size_t total = 0;
    const char *name = "";
    size_t done = e200_filer_search_done(a->search, &total, &name);
    char lines[3][96];
    snprintf(lines[0], sizeof lines[0], "%s", name[0] ? name : " ");
    snprintf(lines[1], sizeof lines[1], "%zu of %zu files", done, total);
    snprintf(lines[2], sizeof lines[2], "Found in %zu", e200_filer_search_hits(a->search));
    int bw = r.cols - 4 < 44 ? r.cols - 4 : 44, bh = 6;
    int col = r.col + (r.cols - bw) / 2, row = r.row + (r.rows - bh) / 2;
    box_frame(g, col, row, bw, bh, "Text Search");
    for (int i = 0; i < 3; i++) e200_grid_put(g, col + 2, row + 2 + i, lines[i], bw - 4, E200_ATTR_NORMAL);
}

/* Text Search Results: the directory, the text, the files that have it. */
static void draw_results(e200_filer_app *a, const e200_grid *g, const e200_layout *l)
{
    const e200_region r = l->content;
    size_t n = e200_filer_search_hits(a->search);
    int bw = r.cols - 2 < 56 ? r.cols - 2 : 56;
    int bh = r.rows - 1 < 14 ? r.rows - 1 : 14;
    int col = r.col + (r.cols - bw) / 2, row = r.row + (r.rows - bh) / 2;
    box_frame(g, col, row, bw, bh, "Text Search Results");
    char line[E200_PATH_MAX + 16];
    snprintf(line, sizeof line, "Directory: %s", a->search_shown);
    e200_grid_put(g, col + 1, row + 1, line, bw - 2, E200_ATTR_NORMAL);
    snprintf(line, sizeof line, "Text found: %s", a->search_text);
    e200_grid_put(g, col + 1, row + 2, line, bw - 2, E200_ATTR_NORMAL);
    int list_row = row + 3, list_rows = bh - 4;
    if (list_rows < 1) list_rows = 1;
    if (a->res_sel < a->res_top) a->res_top = a->res_sel;
    if (a->res_sel >= a->res_top + (size_t)list_rows) a->res_top = a->res_sel - (size_t)list_rows + 1;
    for (int k = 0; k < list_rows; k++) {
        size_t i = a->res_top + (size_t)k;
        if (i >= n) break;
        unsigned attrs = i == a->res_sel ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        e200_grid_fill(g, col + 2, list_row + k, bw - 4, 1, attrs);
        e200_grid_put(g, col + 3, list_row + k, e200_filer_search_hit(a->search, i), bw - 6, attrs);
    }
    e200_rect frame = e200_grid_rect(g, col + 2, list_row, bw - 4, list_rows);
    e200_fb_frame_rect(g->fb, frame);
}

/* The progress of a job, in a box over the windows. */
static void draw_job(e200_filer_app *a, const e200_grid *g, const e200_layout *l)
{
    const e200_region r = l->content;
    e200_fsjob_progress pr;
    e200_fsjob_progress_of(a->job, &pr);
    const char *title = a->job_backup                    ? "Backup Files"
                        : a->job_kind == E200_FSJOB_COPY ? "File Copy"
                        : a->job_kind == E200_FSJOB_MOVE ? "File Move"
                                                         : "File Delete";
    char lines[3][96];
    int n = 0;
    snprintf(lines[n++], sizeof lines[0], "%s", pr.name[0] ? pr.name : " ");
    if (e200_fsjob_state_of(a->job) == E200_FSJOB_SCANNING)
        snprintf(lines[n++], sizeof lines[0], "Looking: %zu files", pr.files_total);
    else
        snprintf(lines[n++], sizeof lines[0], "%zu of %zu files", pr.files_done, pr.files_total);
    if (a->job_kind != E200_FSJOB_DELETE && pr.bytes_total) {
        char d[32], t[32];
        e200_filer_thousands(pr.bytes_done, d, sizeof d);
        e200_filer_thousands(pr.bytes_total, t, sizeof t);
        snprintf(lines[n++], sizeof lines[0], "%s of %s bytes", d, t);
    }
    int bw = r.cols - 4 < 44 ? r.cols - 4 : 44;
    int bh = 2 + n + 1;
    int col = r.col + (r.cols - bw) / 2, row = r.row + (r.rows - bh) / 2;
    box_frame(g, col, row, bw, bh, title);
    for (int i = 0; i < n; i++) e200_grid_put(g, col + 2, row + 2 + i, lines[i], bw - 4, E200_ATTR_NORMAL);
}

/* Connect: the field, and the hosts of the alias file below it. */
static void draw_connect(e200_filer_app *a, const e200_grid *g, const e200_layout *l)
{
    const e200_region r = l->content;
    int n = a->aliases ? a->aliases->count : 0;
    int bw = r.cols - 2 < 56 ? r.cols - 2 : 56;
    int bh = r.rows - 1 < 4 + n ? r.rows - 1 : 4 + n;
    if (bh < 5) bh = r.rows < 5 ? r.rows : 5;
    int col = r.col + (r.cols - bw) / 2, row = r.row + (r.rows - bh) / 2;
    box_frame(g, col, row, bw, bh, "Connect");
    const char *label = "Host: ";
    int lw = e200_text_cells(g->font, label);
    e200_grid_put(g, col + 1, row + 1, label, bw - 2, E200_ATTR_NORMAL);
    int fx = col + 1 + lw, fw = bw - 2 - lw;
    if (fw > 1) {
        /* The end of what is typed, and the cursor after it. */
        const char *t = a->conn_text;
        while (*t && e200_text_cells(g->font, t) > fw - 1) t++;
        int x = e200_grid_put(g, fx, row + 1, t, fw - 1, E200_ATTR_NORMAL);
        e200_grid_put(g, fx + x, row + 1, " ", 1, E200_ATTR_INVERSE);
        e200_rect u = e200_grid_rect(g, fx, row + 1, fw, 1);
        e200_fb_hline(g->fb, u.x, u.y + u.h - 1, u.w, 1);
    }
    const char *hint = a->conn_msg[0] ? a->conn_msg
                       : n ? "Up, Down: a host; or type user@host"
                           : "Type user@host[:port]";
    e200_grid_put(g, col + 1, row + 2, hint, bw - 2, a->conn_msg[0] ? E200_ATTR_BOLD : E200_ATTR_DIM);
    int list_row = row + 3, list_rows = bh - 4;
    if (list_rows < 1 || n == 0) return;
    if (a->conn_sel >= 0 && a->conn_sel < a->conn_top) a->conn_top = a->conn_sel;
    if (a->conn_sel >= a->conn_top + list_rows) a->conn_top = a->conn_sel - list_rows + 1;
    for (int k = 0; k < list_rows; k++) {
        int i = a->conn_top + k;
        if (i >= n) break;
        const e200_ssh_alias *e = &a->aliases->items[i];
        char line[E200_SSH_ALIAS_MAX + E200_SSH_HOST_MAX + E200_SSH_USER_MAX + 16];
        const char *host = e->host[0] ? e->host : e->alias;
        const char *port = e->port[0] && strcmp(e->port, "22") != 0 ? e->port : NULL;
        snprintf(line, sizeof line, "%-12s %s%s%s%s%s", e->alias, e->user, e->user[0] ? "@" : "",
                 host, port ? ":" : "", port ? port : "");
        unsigned attrs = i == a->conn_sel ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        e200_grid_fill(g, col + 2, list_row + k, bw - 4, 1, attrs);
        e200_grid_put(g, col + 3, list_row + k, line, bw - 6, attrs);
    }
    e200_rect frame = e200_grid_rect(g, col + 2, list_row, bw - 4, list_rows);
    e200_fb_frame_rect(g->fb, frame);
}

static void render(void *self, e200_fb *fb)
{
    e200_filer_app *a = self;
    e200_fb_clear(fb);
    const e200_font *font = e200_font_by_px(a->font_px);
    if (!font) font = &e200_font_shinonome16;
    e200_grid g;
    e200_layout lay;
    if (e200_grid_init(&g, fb, font) != 0) return;
    if (!e200_layout_compute(&g, &lay)) {
        e200_grid_put(&g, 0, 0, "Screen too small", -1, E200_ATTR_NORMAL);
        return;
    }
    if (a->mode == E200_FILER_HELP) {
        e200_help_draw(&a->help, &g, &lay);
        return;
    }
    if (a->mode == E200_FILER_VIEW) {
        draw_view(a, &g, &lay);
        return;
    }
    const e200_region r = lay.content;
    a->narrow = r.cols < SPLIT_COLS;
    char info[96], conn[96];
    const char *rs = remote_status(a, conn, sizeof conn);
    if (a->msg[0])
        snprintf(info, sizeof info, "%s", a->msg);
    else if (rs && (a->rgo || e200_remote_state_of(a->remote, NULL) != E200_REMOTE_READY ||
                    on_server(a, cur(a))))
        snprintf(info, sizeof info, "%s", rs);
    else if (a->typed_len)
        snprintf(info, sizeof info, "Find: %s", a->typed);
    else
        snprintf(info, sizeof info, cur(a)->tree ? "Directory Tree" : "File List");
    e200_status_draw(&g, &lay, "Filer", info);

    int rows = r.rows - 2; /* the title row and the foot row */
    if (rows < 1) rows = 1;
    a->rows = rows;
    a->content_cols = r.cols;
    a->content_rows = r.rows;
    a->font = font;
    if (a->split && !a->narrow) {
        /* The same width each, so that both show the same columns. */
        int w0 = (r.cols - 1) / 2;
        draw_pane(a, &g, 0, r.col, r.row, w0, rows);
        draw_pane(a, &g, 1, r.col + w0 + 1, r.row, w0, rows);
        e200_rect sep = e200_grid_rect(&g, r.col + w0, r.row, 1, rows + 1);
        e200_fb_vline(fb, (int16_t)(sep.x + sep.w / 2), sep.y, sep.h, 1);
    } else {
        draw_pane(a, &g, a->active, r.col, r.row, r.cols, rows);
    }
    e200_rect rule = e200_grid_rect(&g, r.col, r.row + r.rows - 1, r.cols, 1);
    e200_fb_hline(fb, rule.x, rule.y - 1, rule.w, 1); /* under the list, above the counts */
    draw_foot(a, &g, r.col, r.row + r.rows - 1, r.cols);

    static const char *const split_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "Copy", "Move", "Filtr", "Goto", "Remot", "Full", "View", "", "Conn"};
    static const char *const full_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "Copy", "Move", "Filtr", "Goto", "Remot", "Split", "View", "", "Conn"};
    static const char *const narrow_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "Copy", "Move", "Filtr", "Goto", "Remot", "Other", "View", "", "Conn"};
    static const char *const ok_cancel_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "OK"};
    static const char *const job_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", ""};
    static const char *const results_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "View", "", "OK"};
    bool over = a->mode == E200_FILER_MENU || a->mode == E200_FILER_DIALOG ||
                a->mode == E200_FILER_CONNECT;
    const char *const *base = a->narrow ? narrow_keys : a->split ? split_keys : full_keys;
    const char *keys[E200_KEYBAR_MAX_KEYS];
    for (int i = 0; i < E200_KEYBAR_MAX_KEYS; i++) keys[i] = base[i];
    /* F8 and F9 after Filer's: View and Tree in a list; Sync or Unsync
     * and List in a tree; nothing on F9 while synced. */
    if (cur(a)->tree) keys[7] = a->sync ? "Unsync" : "Sync";
    keys[8] = a->sync ? "" : cur(a)->tree ? "List" : "Tree";
    if (on_server(a, cur(a))) keys[5] = "Local";
    if (a->remote) keys[9] = "Disc";
    e200_keybar_draw(&g, &lay,
                     over                              ? ok_cancel_keys
                     : a->mode == E200_FILER_JOB ||
                               a->mode == E200_FILER_SEARCH ? job_keys
                     : a->mode == E200_FILER_RESULTS   ? results_keys
                                                       : keys);
    if (a->job && (a->mode == E200_FILER_JOB || a->dlg_kind == D_REPLACE)) draw_job(a, &g, &lay);
    if (a->search && a->mode == E200_FILER_SEARCH) draw_search(a, &g, &lay);
    if (a->search && a->mode == E200_FILER_RESULTS) draw_results(a, &g, &lay);
    if (a->mode == E200_FILER_MENU) {
        e200_menu_bar bar = filer_bar(a);
        e200_menu_draw(&bar, &a->menu, &g, 0, lay.keys.rows ? lay.keys.row : g.rows);
    }
    if (a->mode == E200_FILER_CONNECT) draw_connect(a, &g, &lay);
    if (a->mode == E200_FILER_DIALOG) e200_dialog_draw(&a->dlg, &g, &lay, NULL, NULL);
}

/* ---- On the host ------------------------------------------------------------ */

/* The server's file system for notes, when Filer is not using it. */
static const e200_fs *notes_fs(e200_filer_app *a)
{
    if (!a->remote || e200_remote_state_of(a->remote, NULL) != E200_REMOTE_READY) return NULL;
    if (a->job || a->pend) return NULL;
    return e200_remote_fs(a->remote);
}

/* Notes on the server (rnote.h): opening and sending. True if the screen
 * changed. */
static bool notes_tick(e200_filer_app *a)
{
    if (!a->rn) return false;
    const e200_fs *fs = notes_fs(a);
    if (!fs && a->remote && e200_rnote_busy(a->rn)) return false; /* Filer's job first */
    const char *path = NULL, *text = NULL;
    e200_rnote_event ev = e200_rnote_tick(a->rn, fs, a->remote ? e200_remote_name(a->remote) : "",
                                          &path, &text);
    char msg[sizeof a->msg];
    const char *slash = path ? strrchr(path, '/') : NULL;
    const char *name = slash ? slash + 1 : path ? path : "";
    switch (ev) {
    case E200_RNOTE_EV_OPEN:
        a->msg[0] = '\0';
        if (!a->host || !e200_host_open_file(a->host, path)) error_box(a, "Notes cannot open", name);
        return true;
    case E200_RNOTE_EV_FAILED:
        if (a->mode == E200_FILER_MAIN) {
            a->msg[0] = '\0';
            error_box(a, text, name);
        } else {
            set_msg(a, text);
        }
        return true;
    case E200_RNOTE_EV_SENT:
        snprintf(msg, sizeof msg, "Sent %s", name);
        set_msg(a, msg);
        refresh_server(a);
        return true;
    case E200_RNOTE_EV_CONFLICT:
        snprintf(msg, sizeof msg, "Changed there: kept as %s", text);
        set_msg(a, msg);
        refresh_server(a);
        return true;
    default: return false;
    }
}

static bool tick(void *self, uint64_t now_ms, bool online)
{
    e200_filer_app *a = self;
    (void)online;
    bool remote_changed = false;
    if (a->remote) {
        remote_changed = remote_tick(a);
        if (pend_tick(a)) remote_changed = true;
    }
    if (notes_tick(a)) remote_changed = true;
    if (a->search && a->mode == E200_FILER_SEARCH) {
        long long start = mono_ms();
        bool more = true;
        while (more && mono_ms() - start < JOB_TICK_MS)
            more = e200_filer_search_step(a->search, JOB_BUDGET);
        if (!more) {
            search_finish(a);
            return true;
        }
        if (now_ms - a->job_drawn_ms >= JOB_DRAW_MS) {
            a->job_drawn_ms = now_ms;
            return true;
        }
        return false;
    }
    if (!a->job || a->job_asked) return remote_changed;
    e200_fsjob_state st = e200_fsjob_state_of(a->job);
    long long start = mono_ms();
    /* A call to the server not answered yet: the next tick goes on. */
    while ((st == E200_FSJOB_SCANNING || st == E200_FSJOB_RUNNING) &&
           mono_ms() - start < JOB_TICK_MS) {
        st = e200_fsjob_step(a->job, JOB_BUDGET);
        if (e200_fsjob_waiting(a->job)) break;
    }
    if (st == E200_FSJOB_ASK_REPLACE) {
        open_replace(a);
        return true;
    }
    if (st != E200_FSJOB_SCANNING && st != E200_FSJOB_RUNNING) {
        job_finish(a);
        return true;
    }
    if (now_ms - a->job_drawn_ms >= JOB_DRAW_MS) {
        a->job_drawn_ms = now_ms;
        return true;
    }
    return remote_changed;
}

static void notes_saved(void *ctx, const char *path)
{
    e200_filer_app *a = ctx;
    if (a->rn) e200_rnote_saved(a->rn, path);
}

static int notes_state(void *ctx, const char *path)
{
    e200_filer_app *a = ctx;
    return a->rn ? (int)e200_rnote_state_of(a->rn, path) : (int)E200_RNOTE_NOT;
}

const e200_app_remote *e200_filer_app_notes(e200_filer_app *a)
{
    a->notes = (e200_app_remote){a, notes_saved, notes_state};
    return &a->notes;
}

void e200_filer_app_set_editing(e200_filer_app *a, bool (*fn)(void *ctx, const char *path),
                                void *ctx)
{
    if (a->rn) e200_rnote_set_editing(a->rn, fn, ctx);
}

static bool wants_tick(const void *self)
{
    const e200_filer_app *a = self;
    if (a->remote) {
        e200_remote_state st = e200_remote_state_of(a->remote, NULL);
        if (st == E200_REMOTE_CONNECTING || a->rgo || a->pend || e200_remote_reading(a->remote) ||
            e200_remote_busy(a->remote))
            return true;
    }
    if (a->rn && (e200_rnote_busy(a->rn) ||
                  (a->remote && e200_remote_state_of(a->remote, NULL) == E200_REMOTE_READY &&
                   e200_rnote_waiting(a->rn, e200_remote_name(a->remote)))))
        return true;
    return (a->job && !a->job_asked) || (a->search && a->mode == E200_FILER_SEARCH);
}

static void reopen(void *self)
{
    e200_filer_app *a = self;
    a->mode = E200_FILER_MAIN;
    refresh(a);
}

static void shown(void *self)
{
    e200_filer_app *a = self;
    if (!a->job) refresh(a);
}

static const uint8_t filer_icon[E200_HOST_ICON_PX * 4] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x3F, 0xE0, 0x00, 0x00,
    0x40, 0x10, 0x00, 0x00, 0x40, 0x0F, 0xFF, 0xFC,
    0x40, 0x00, 0x00, 0x02, 0x40, 0x00, 0x00, 0x02,
    0x43, 0xFF, 0xFF, 0xC2, 0x42, 0x00, 0x00, 0x42,
    0x42, 0xFF, 0xFE, 0x42, 0x42, 0x00, 0x00, 0x42,
    0x42, 0xFF, 0xF0, 0x42, 0x42, 0x00, 0x00, 0x42,
    0x7F, 0xFF, 0xFF, 0xFE, 0x40, 0x00, 0x00, 0x02,
    0x5F, 0xFF, 0xFF, 0xFA, 0x40, 0x00, 0x00, 0x02,
    0x40, 0x00, 0x00, 0x02, 0x40, 0x00, 0x00, 0x02,
    0x40, 0x00, 0x00, 0x02, 0x40, 0x00, 0x00, 0x02,
    0x40, 0x00, 0x00, 0x02, 0x40, 0x00, 0x00, 0x02,
    0x40, 0x00, 0x00, 0x02, 0x40, 0x00, 0x00, 0x02,
    0x40, 0x00, 0x00, 0x02, 0x7F, 0xFF, 0xFF, 0xFE,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const e200_host_app e200_filer_host_app = {
    .name = "Filer",
    .key = key,
    .render = render,
    .tick = tick,
    .wants_tick = wants_tick,
    .reopen = reopen,
    .icon = filer_icon,
    .shown = shown,
};
