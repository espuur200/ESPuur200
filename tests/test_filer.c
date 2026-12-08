#define _POSIX_C_SOURCE 200809L
/* Filer: the local file system (fs.h), the windows (filer.h), the jobs
 * (fsjob.h) and the app (filer_app.h), on a temporary tree. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "check.h"
#include "e200/app.h"
#include "e200/filer.h"
#include "e200/filer_app.h"
#include "e200/fs.h"
#include "e200/fsjob.h"
#include "e200/host.h"
#include "e200/profile.h"
#include "e200/rnote.h"
#include "e200/safefile.h"

static char root[256];

static void rm_tree(const char *path)
{
    DIR *d = opendir(path);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char p[1024];
            snprintf(p, sizeof p, "%.700s/%.255s", path, de->d_name);
            rm_tree(p);
        }
        closedir(d);
        rmdir(path);
    } else {
        unlink(path);
    }
}

static const char *at(const char *rel)
{
    static char buf[4][1024];
    static int k;
    k = (k + 1) % 4;
    snprintf(buf[k], sizeof buf[k], "%s/%.700s", root, rel);
    return buf[k];
}

static void put_file(const char *rel, const char *text)
{
    FILE *f = fopen(at(rel), "wb");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

static void put_bytes(const char *rel, size_t n)
{
    FILE *f = fopen(at(rel), "wb");
    if (!f) return;
    for (size_t i = 0; i < n; i++) fputc((int)(i * 7 % 251), f);
    fclose(f);
}

/* The file's contents, or "" (static). */
static const char *read_file(const char *rel)
{
    static char buf[4096];
    buf[0] = '\0';
    FILE *f = fopen(at(rel), "rb");
    if (!f) return "(missing)";
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

static bool same_bytes(const char *a, const char *b)
{
    FILE *x = fopen(at(a), "rb"), *y = fopen(at(b), "rb");
    bool same = x && y;
    while (same) {
        int c = fgetc(x), d = fgetc(y);
        if (c != d) same = false;
        if (c == EOF || d == EOF) break;
    }
    if (x) fclose(x);
    if (y) fclose(y);
    return same;
}

static bool exists(const char *rel)
{
    struct stat st;
    return stat(at(rel), &st) == 0;
}

static void fresh(void)
{
    rm_tree(root);
    mkdir(root, 0777);
}

/* No ".NAME.e200part" left anywhere under rel. */
static bool no_parts(const char *rel)
{
    DIR *d = opendir(at(rel));
    if (!d) return true;
    bool ok = true;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strstr(de->d_name, E200_FILER_PART)) ok = false;
        if (de->d_name[0] != '.' || (strcmp(de->d_name, ".") && strcmp(de->d_name, ".."))) {
            char sub[1024];
            snprintf(sub, sizeof sub, "%.700s/%.255s", rel, de->d_name);
            struct stat st;
            if (de->d_name[0] != '.' && stat(at(sub), &st) == 0 && S_ISDIR(st.st_mode) &&
                !no_parts(sub))
                ok = false;
        }
    }
    closedir(d);
    return ok;
}

/* ---- fs_local -------------------------------------------------------------- */

static int count_entries;
static bool count_fn(void *arg, const char *name, const e200_fs_info *info)
{
    (void)arg;
    (void)name;
    (void)info;
    count_entries++;
    return true;
}

static void test_fs_local(void)
{
    fresh();
    const e200_fs *fs = &e200_fs_local;
    CHECK_EQ(fs->mkdir(NULL, at("d")), E200_FS_OK);
    CHECK_EQ(fs->mkdir(NULL, at("d")), E200_FS_EXISTS);
    e200_fs_err err;
    void *f = fs->open(NULL, at("d/a.txt"), true, &err);
    CHECK(f != NULL);
    CHECK_EQ(fs->write(NULL, f, "hello", 5), E200_FS_OK);
    CHECK_EQ(fs->close(NULL, f), E200_FS_OK);
    e200_fs_info info;
    CHECK_EQ(fs->stat(NULL, at("d/a.txt"), &info), E200_FS_OK);
    CHECK_EQ(info.kind, E200_FS_FILE);
    CHECK_EQ(info.size, 5);
    CHECK_EQ(fs->stat(NULL, at("d/none"), &info), E200_FS_MISSING);
    CHECK(fs->open(NULL, at("d/none"), false, &err) == NULL);
    CHECK_EQ(err, E200_FS_MISSING);

    put_file("d/b.txt", "bee");
    CHECK_EQ(fs->rename(NULL, at("d/a.txt"), at("d/b.txt")), E200_FS_EXISTS);
    CHECK_EQ(strcmp(read_file("d/b.txt"), "bee"), 0);
    CHECK_EQ(fs->replace(NULL, at("d/a.txt"), at("d/b.txt")), E200_FS_OK);
    CHECK_EQ(strcmp(read_file("d/b.txt"), "hello"), 0);
    CHECK(!exists("d/a.txt"));

    /* As on FAT, where a rename will not go onto a file. */
    int (*old)(const char *, const char *) = e200_safe_rename;
    put_file("d/c.txt", "sea");
    put_file("d/new", "new");
    e200_safe_rename = NULL;
    extern int fat_rename(const char *, const char *);
    e200_safe_rename = fat_rename;
    CHECK_EQ(fs->replace(NULL, at("d/new"), at("d/c.txt")), E200_FS_OK);
    e200_safe_rename = old;
    CHECK_EQ(strcmp(read_file("d/c.txt"), "new"), 0);
    CHECK(!exists("d/c.txt" E200_SAFE_OLD));

    CHECK_EQ(fs->set_mtime(NULL, at("d/c.txt"), 1000000000), E200_FS_OK);
    CHECK_EQ(fs->stat(NULL, at("d/c.txt"), &info), E200_FS_OK);
    CHECK_EQ(info.mtime, 1000000000);

    count_entries = 0;
    CHECK_EQ(fs->list(NULL, at("d"), count_fn, NULL), E200_FS_OK);
    CHECK_EQ(count_entries, 2);
    CHECK_EQ(fs->rmdir(NULL, at("d")), E200_FS_NOT_EMPTY);
    CHECK_EQ(fs->remove(NULL, at("d/b.txt")), E200_FS_OK);
    CHECK_EQ(fs->remove(NULL, at("d/c.txt")), E200_FS_OK);
    CHECK_EQ(fs->rmdir(NULL, at("d")), E200_FS_OK);

    CHECK_EQ(e200_fs_make_dirs(fs, at("x/y/z")), E200_FS_OK);
    CHECK(exists("x/y/z"));
    CHECK_EQ(e200_fs_make_dirs(fs, at("x/y/z")), E200_FS_OK);
    put_file("x/f", "");
    CHECK_EQ(e200_fs_make_dirs(fs, at("x/f/g")), E200_FS_EXISTS);
}

int fat_rename(const char *from, const char *to)
{
    struct stat st;
    if (stat(to, &st) == 0) return -1;
    return rename(from, to);
}

/* ---- The windows ------------------------------------------------------------ */

static void test_pane(void)
{
    fresh();
    mkdir(at("notes"), 0777);
    mkdir(at("Beta"), 0777);
    mkdir(at(".hidden"), 0777);
    put_file("b.md", "bb");
    put_file("A.txt", "a");
    put_file("c.MD", "cccc");
    put_file(".dot", "");
    put_file(".x.md" E200_FILER_PART, "part");
    put_file("gone.md" E200_SAFE_OLD, "kept"); /* a save cut short */

    e200_filer_opts o;
    e200_filer_opts_init(&o);
    e200_filer_pane p;
    e200_filer_pane_init(&p, &e200_fs_local, root);
    CHECK_EQ(e200_filer_read(&p, &o, NULL), E200_FS_OK);
    /* Directories first, then files, by name with case aside. */
    const char *want[] = {"Beta", "notes", "A.txt", "b.md", "c.MD", "gone.md"};
    CHECK_EQ(p.count, 6);
    for (size_t i = 0; i < 6 && i < p.count; i++) CHECK_EQ(strcmp(e200_filer_name(&p, i), want[i]), 0);
    CHECK(!exists(".x.md" E200_FILER_PART)); /* removed */
    CHECK_EQ(strcmp(read_file("gone.md"), "kept"), 0); /* put right */

    e200_filer_counts c;
    e200_filer_count(&p, false, &c);
    CHECK_EQ(c.dirs, 2);
    CHECK_EQ(c.files, 4);
    CHECK_EQ(c.bytes, 1 + 2 + 4 + 4);

    o.hidden = true;
    e200_filer_read(&p, &o, NULL);
    CHECK_EQ(p.count, 8);
    o.hidden = false;

    strcpy(o.filter, "*.md");
    e200_filer_read(&p, &o, NULL);
    CHECK_EQ(p.count, 5); /* two directories, b.md, c.MD, gone.md */
    strcpy(o.filter, "*.txt;b*");
    e200_filer_read(&p, &o, NULL);
    CHECK_EQ(p.count, 4);
    strcpy(o.filter, "*.*");
    e200_filer_read(&p, &o, NULL);
    CHECK_EQ(p.count, 6);
    CHECK(e200_filer_match("*", "x"));
    CHECK(e200_filer_match("?.md", "日.md"));
    CHECK(!e200_filer_match("?.md", "ab.md"));
    CHECK(e200_filer_match("", "anything"));

    o.sort = E200_FILER_BY_SIZE;
    o.descending = true;
    e200_filer_read(&p, &o, NULL);
    /* Directories still first (reversed among themselves), files by size. */
    CHECK_EQ(p.items[2].info.size, 4);
    CHECK_EQ(p.items[5].info.size, 1);
    e200_filer_opts_init(&o);

    /* Tags and the choice survive a reading. */
    e200_filer_read(&p, &o, "b.md");
    CHECK_EQ(strcmp(e200_filer_name(&p, p.sel), "b.md"), 0);
    e200_filer_tag(&p, p.sel, true);
    put_file("aaa.md", "");
    e200_filer_read(&p, &o, NULL);
    CHECK_EQ(strcmp(e200_filer_name(&p, p.sel), "b.md"), 0);
    CHECK(p.items[p.sel].tagged);
    CHECK_EQ(e200_filer_tagged(&p), 1);

    /* Into a directory: ".." first; up again chooses it. */
    CHECK_EQ(e200_filer_go(&p, &o, "notes", NULL), E200_FS_OK);
    CHECK_EQ(p.count, 1);
    CHECK(p.items[0].up);
    CHECK_EQ(e200_filer_tagged(&p), 0);
    CHECK(e200_filer_up(&p, &o));
    CHECK_EQ(strcmp(e200_filer_name(&p, p.sel), "notes"), 0);
    CHECK(!e200_filer_up(&p, &o));
    CHECK(e200_filer_go(&p, &o, "nowhere", NULL) != E200_FS_OK);
    CHECK_EQ(p.rel[0], '\0');

    /* Typing a name. */
    CHECK(e200_filer_seek(&p, "c", 0));
    CHECK_EQ(strcmp(e200_filer_name(&p, p.sel), "c.MD"), 0);
    CHECK(e200_filer_seek(&p, "NO", 0));
    CHECK_EQ(strcmp(e200_filer_name(&p, p.sel), "notes"), 0);
    CHECK(!e200_filer_seek(&p, "zz", 0));

    char rel[E200_PATH_MAX];
    CHECK(e200_filer_resolve("notes", "x", rel, sizeof rel) && !strcmp(rel, "notes/x"));
    CHECK(e200_filer_resolve("notes", "/x/./y/", rel, sizeof rel) && !strcmp(rel, "x/y"));
    CHECK(e200_filer_resolve("notes", "..", rel, sizeof rel) && !strcmp(rel, ""));
    CHECK(e200_filer_resolve("notes", "/", rel, sizeof rel) && !strcmp(rel, ""));
    CHECK(!e200_filer_resolve("notes", "../..", rel, sizeof rel));
    CHECK(!e200_filer_resolve("", "/../etc", rel, sizeof rel));

    char t[32];
    e200_filer_thousands(1234567, t, sizeof t);
    CHECK_EQ(strcmp(t, "1,234,567"), 0);
    e200_filer_thousands(999, t, sizeof t);
    CHECK_EQ(strcmp(t, "999"), 0);
    e200_filer_pane_free(&p);
}

/* ---- Jobs ------------------------------------------------------------------- */

static e200_fsjob_state run(e200_fsjob *j, size_t budget)
{
    e200_fsjob_state st;
    int guard = 0;
    do st = e200_fsjob_step(j, budget);
    while ((st == E200_FSJOB_RUNNING || st == E200_FSJOB_SCANNING) && ++guard < 100000);
    return st;
}

static e200_fsjob *job1(e200_fsjob_kind k, const e200_fs *dst, const char *src, const char *target,
                        bool as_name)
{
    const char *s[1] = {src};
    return e200_fsjob_new(k, &e200_fs_local, dst, s, 1, target, as_name);
}

/* A file system that fails writes after `limit` bytes, or says it has
 * `room` bytes left. */
static size_t write_limit, written;
static uint64_t room_left;
static e200_fs_err limited_write(void *ctx, void *file, const void *buf, size_t n)
{
    if (written + n > write_limit) return E200_FS_FULL;
    written += n;
    return e200_fs_local.write(ctx, file, buf, n);
}
static bool small_room(void *ctx, const char *path, uint64_t *out)
{
    (void)ctx;
    (void)path;
    *out = room_left;
    return true;
}

static void test_jobs(void)
{
    fresh();
    mkdir(at("src"), 0777);
    mkdir(at("src/sub"), 0777);
    mkdir(at("src/sub/deeper"), 0777);
    mkdir(at("dst"), 0777);
    put_file("src/a.md", "alpha");
    put_bytes("src/sub/big.bin", 100000);
    put_file("src/sub/deeper/日本.md", "nihon");
    struct utimbuf t = {1500000000, 1500000000};
    utime(at("src/a.md"), &t);

    /* A tree, with times. */
    e200_fsjob *j = job1(E200_FSJOB_COPY, &e200_fs_local, at("src"), at("dst"), false);
    CHECK_EQ(run(j, 1000), E200_FSJOB_DONE);
    e200_fsjob_progress pr;
    e200_fsjob_progress_of(j, &pr);
    CHECK_EQ(pr.files_total, 3);
    CHECK_EQ(pr.files_done, 3);
    CHECK_EQ(pr.bytes_total, 5 + 100000 + 5);
    CHECK_EQ(pr.bytes_done, pr.bytes_total);
    e200_fsjob_free(j);
    CHECK_EQ(strcmp(read_file("dst/src/a.md"), "alpha"), 0);
    CHECK(same_bytes("src/sub/big.bin", "dst/src/sub/big.bin"));
    CHECK_EQ(strcmp(read_file("dst/src/sub/deeper/日本.md"), "nihon"), 0);
    struct stat st;
    stat(at("dst/src/a.md"), &st);
    CHECK_EQ((long long)st.st_mtime, 1500000000);
    CHECK(no_parts("dst"));

    /* Onto itself, and into itself. */
    j = job1(E200_FSJOB_COPY, &e200_fs_local, at("src/a.md"), at("src"), false);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_FAILED);
    e200_fsjob_free(j);
    j = job1(E200_FSJOB_COPY, &e200_fs_local, at("src"), at("src/sub"), false);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_FAILED);
    const char *name, *text;
    e200_fsjob_error(j, &name, &text);
    CHECK(strstr(text, "itself") != NULL);
    e200_fsjob_free(j);
    CHECK(!exists("src/sub/src"));

    /* A file there: No keeps it, Yes replaces it, All every one. */
    put_file("dst/src/a.md", "old");
    j = job1(E200_FSJOB_COPY, &e200_fs_local, at("src"), at("dst"), false);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_ASK_REPLACE);
    CHECK_EQ(strcmp(e200_fsjob_asking(j), "a.md"), 0);
    e200_fsjob_answer(j, E200_FSJOB_NO);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_ASK_REPLACE); /* big.bin */
    e200_fsjob_answer(j, E200_FSJOB_ALL);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_DONE);
    CHECK_EQ(e200_fsjob_skipped(j), 1);
    e200_fsjob_free(j);
    CHECK_EQ(strcmp(read_file("dst/src/a.md"), "old"), 0);
    j = job1(E200_FSJOB_COPY, &e200_fs_local, at("src/a.md"), at("dst/src"), false);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_ASK_REPLACE);
    e200_fsjob_answer(j, E200_FSJOB_YES);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_DONE);
    e200_fsjob_free(j);
    CHECK_EQ(strcmp(read_file("dst/src/a.md"), "alpha"), 0);

    /* A new name for one file. */
    j = job1(E200_FSJOB_COPY, &e200_fs_local, at("src/a.md"), at("dst/renamed.md"), true);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_DONE);
    e200_fsjob_free(j);
    CHECK_EQ(strcmp(read_file("dst/renamed.md"), "alpha"), 0);

    /* Cancelled half way: nothing half written, the old file kept. */
    put_file("dst/big.bin", "previous");
    j = job1(E200_FSJOB_COPY, &e200_fs_local, at("src/sub/big.bin"), at("dst"), false);
    CHECK_EQ(e200_fsjob_step(j, 1), E200_FSJOB_SCANNING);
    run(j, 1);
    CHECK_EQ(e200_fsjob_state_of(j), E200_FSJOB_ASK_REPLACE);
    e200_fsjob_answer(j, E200_FSJOB_YES);
    e200_fsjob_step(j, 40000); /* part of it */
    CHECK_EQ(e200_fsjob_state_of(j), E200_FSJOB_RUNNING);
    CHECK(!no_parts("dst"));
    e200_fsjob_cancel(j);
    CHECK_EQ(e200_fsjob_state_of(j), E200_FSJOB_CANCELLED);
    e200_fsjob_free(j);
    CHECK(no_parts("dst"));
    CHECK_EQ(strcmp(read_file("dst/big.bin"), "previous"), 0);

    /* The card full part way: an error, nothing half written. */
    e200_fs full = e200_fs_local;
    full.write = limited_write;
    write_limit = 50000;
    written = 0;
    j = job1(E200_FSJOB_COPY, &full, at("src/sub/big.bin"), at("dst"), false);
    run(j, 1 << 20);
    e200_fsjob_answer(j, E200_FSJOB_YES);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_FAILED);
    CHECK_EQ(e200_fsjob_error(j, NULL, NULL), E200_FS_FULL);
    e200_fsjob_free(j);
    CHECK(no_parts("dst"));
    CHECK_EQ(strcmp(read_file("dst/big.bin"), "previous"), 0);

    /* Not enough room, known before writing. */
    e200_fs tight = e200_fs_local;
    tight.free_space = small_room;
    room_left = 1000;
    j = job1(E200_FSJOB_COPY, &tight, at("src"), at("dst/again"), false);
    mkdir(at("dst/again"), 0777);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_FAILED);
    CHECK_EQ(e200_fsjob_error(j, NULL, NULL), E200_FS_FULL);
    e200_fsjob_free(j);
    CHECK(!exists("dst/again/src"));

    /* Move: a rename when nothing is there. */
    j = job1(E200_FSJOB_MOVE, &e200_fs_local, at("dst/renamed.md"), at("src/sub"), false);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_DONE);
    e200_fsjob_free(j);
    CHECK(!exists("dst/renamed.md"));
    CHECK_EQ(strcmp(read_file("src/sub/renamed.md"), "alpha"), 0);

    /* Move of a tree onto one that is there: merged, the source gone,
     * except for what was kept with No. */
    j = job1(E200_FSJOB_MOVE, &e200_fs_local, at("src"), at("dst"), false);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_ASK_REPLACE);
    e200_fsjob_answer(j, E200_FSJOB_NO); /* a.md */
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_ASK_REPLACE);
    e200_fsjob_answer(j, E200_FSJOB_ALL);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_DONE);
    e200_fsjob_free(j);
    CHECK(exists("src/a.md"));
    CHECK(!exists("src/sub"));
    CHECK_EQ(strcmp(read_file("dst/src/sub/renamed.md"), "alpha"), 0);

    /* Delete a tree. */
    const char *two[2] = {at("dst"), at("src")};
    j = e200_fsjob_new(E200_FSJOB_DELETE, &e200_fs_local, NULL, two, 2, NULL, false);
    CHECK_EQ(run(j, 1), E200_FSJOB_DONE);
    e200_fsjob_progress_of(j, &pr);
    CHECK_EQ(pr.files_done, pr.files_total);
    CHECK(pr.dirs_done >= 2);
    e200_fsjob_free(j);
    CHECK(!exists("dst"));
    CHECK(!exists("src"));
}

/* ---- A file system that answers AGAIN ---------------------------------------
 *
 * Like the server: every call first says AGAIN, and the same call made
 * again gets the answer. What changes things is done at the first call,
 * so that a call never made again is still carried out (fs.h). */

static struct {
    char key[2200];
    e200_fs_err err;
    e200_fs_info info;
    void *file;
    long n;
    int agains;
} M;

/* True if this is the call made again: its answer is in M. Otherwise M
 * is set up for it and the caller does the work. */
/* A call said AGAIN and was never made again: an open's file is closed
 * (the server does the same with the handle). */
static void memo_drop(void)
{
    if (strncmp(M.key, "open|", 5) == 0 && M.file) e200_fs_local.close(NULL, M.file);
    M.file = NULL;
    M.key[0] = '\0';
}

static bool memo(const char *op, const char *a, const char *b, const void *p, size_t n)
{
    char key[sizeof M.key];
    snprintf(key, sizeof key, "%s|%.1000s|%.1000s|%p|%zu", op, a ? a : "", b ? b : "", p, n);
    if (strcmp(key, M.key) == 0) {
        M.key[0] = '\0';
        return true;
    }
    memo_drop();
    snprintf(M.key, sizeof M.key, "%s", key);
    M.agains++;
    return false;
}

static e200_fs_err a_stat(void *ctx, const char *path, e200_fs_info *out)
{
    if (memo("stat", path, NULL, NULL, 0)) {
        *out = M.info;
        return M.err;
    }
    M.err = e200_fs_local.stat(ctx, path, &M.info);
    return E200_FS_AGAIN;
}

static e200_fs_err a_list(void *ctx, const char *dir, e200_fs_entry_fn fn, void *arg)
{
    if (memo("list", dir, NULL, NULL, 0)) return e200_fs_local.list(ctx, dir, fn, arg);
    return E200_FS_AGAIN;
}

#define A_PATH_OP(name, field)                                                             \
    static e200_fs_err name(void *ctx, const char *path)                                   \
    {                                                                                      \
        if (memo(#name, path, NULL, NULL, 0)) return M.err;                                \
        M.err = e200_fs_local.field(ctx, path);                                            \
        return E200_FS_AGAIN;                                                              \
    }
A_PATH_OP(a_mkdir, mkdir)
A_PATH_OP(a_rmdir, rmdir)
A_PATH_OP(a_remove, remove)

#define A_TWO_OP(name, field)                                                              \
    static e200_fs_err name(void *ctx, const char *x, const char *y)                       \
    {                                                                                      \
        if (memo(#name, x, y, NULL, 0)) return M.err;                                      \
        M.err = e200_fs_local.field(ctx, x, y);                                            \
        return E200_FS_AGAIN;                                                              \
    }
A_TWO_OP(a_rename, rename)
A_TWO_OP(a_replace, replace)

static void *a_open(void *ctx, const char *path, bool write, e200_fs_err *err)
{
    if (memo("open", path, write ? "w" : "r", NULL, 0)) {
        *err = M.err;
        return M.file;
    }
    M.file = e200_fs_local.open(ctx, path, write, &M.err);
    *err = E200_FS_AGAIN;
    return NULL;
}

static long a_read(void *ctx, void *file, void *buf, size_t n)
{
    if (memo("read", NULL, NULL, file, n)) return M.n;
    M.n = e200_fs_local.read(ctx, file, buf, n);
    return -(long)E200_FS_AGAIN;
}

static e200_fs_err a_write(void *ctx, void *file, const void *buf, size_t n)
{
    if (memo("write", NULL, NULL, file, n)) return M.err;
    M.err = e200_fs_local.write(ctx, file, buf, n);
    return E200_FS_AGAIN;
}

static e200_fs_err a_close(void *ctx, void *file)
{
    if (memo("close", NULL, NULL, file, 0)) return M.err;
    M.err = e200_fs_local.close(ctx, file);
    return E200_FS_AGAIN;
}

static e200_fs_err a_set_mtime(void *ctx, const char *path, int64_t t)
{
    if (memo("mtime", path, NULL, NULL, (size_t)t)) return M.err;
    M.err = e200_fs_local.set_mtime(ctx, path, t);
    return E200_FS_AGAIN;
}

static const e200_fs again_fs = {
    "Again", NULL,    a_stat,  a_list,  a_mkdir, a_rmdir,     a_remove, a_rename,
    a_replace, a_open, a_read, a_write, a_close, a_set_mtime, NULL,
};
/* A second table, so that a job between the two is not "the same file
 * system" (no rename for Move). */
static const e200_fs again_fs2 = {
    "Again2", NULL,    a_stat,  a_list,  a_mkdir, a_rmdir,     a_remove, a_rename,
    a_replace, a_open, a_read, a_write, a_close, a_set_mtime, NULL,
};

/* Steps until done, as Filer's tick does: a step after each AGAIN. */
static e200_fsjob_state run_waiting(e200_fsjob *j, size_t budget, int *steps)
{
    e200_fsjob_state st;
    int n = 0;
    do {
        st = e200_fsjob_step(j, budget);
        n++;
    } while ((st == E200_FSJOB_RUNNING || st == E200_FSJOB_SCANNING) && n < 200000);
    if (steps) *steps = n;
    return st;
}

static void make_src_tree(void)
{
    mkdir(at("src"), 0777);
    mkdir(at("src/sub"), 0777);
    mkdir(at("src/sub/深い"), 0777);
    put_file("src/a.md", "alpha");
    put_bytes("src/sub/big.bin", 100000);
    put_file("src/sub/深い/日本語メモ.md", "# メモ\n");
    struct utimbuf t = {1500000000, 1500000000};
    utime(at("src/a.md"), &t);
    utime(at("src/sub/big.bin"), &t);
}

static void test_jobs_again(void)
{
    fresh();
    make_src_tree();
    mkdir(at("dst"), 0777);
    M.key[0] = '\0';
    M.agains = 0;

    /* The tree across: the same bytes and times, every call said AGAIN
     * first. */
    char src_path[1024], dst_path[1024];
    snprintf(src_path, sizeof src_path, "%s", at("src"));
    const char *s[1] = {src_path};
    e200_fsjob *j = e200_fsjob_new(E200_FSJOB_COPY, &again_fs, &again_fs2, s, 1, at("dst"), false);
    int steps = 0;
    CHECK_EQ(run_waiting(j, 1 << 20, &steps), E200_FSJOB_DONE);
    CHECK(M.agains > 20);
    CHECK(steps > M.agains / 2);
    e200_fsjob_free(j);
    CHECK(same_bytes("src/sub/big.bin", "dst/src/sub/big.bin"));
    CHECK_EQ(strcmp(read_file("dst/src/sub/深い/日本語メモ.md"), "# メモ\n"), 0);
    struct stat st;
    stat(at("dst/src/a.md"), &st);
    CHECK_EQ((long long)st.st_mtime, 1500000000);
    stat(at("dst/src/sub/big.bin"), &st);
    CHECK_EQ((long long)st.st_mtime, 1500000000);
    CHECK(no_parts("dst"));

    /* Again with Modified files only: nothing to copy. */
    j = e200_fsjob_new(E200_FSJOB_COPY, &again_fs, &again_fs2, s, 1, at("dst"), false);
    e200_fsjob_options(j, true, false);
    CHECK_EQ(run_waiting(j, 1 << 20, NULL), E200_FSJOB_DONE);
    CHECK_EQ(e200_fsjob_unchanged(j), 3);
    e200_fsjob_free(j);

    /* A missing target fails, unless it is to be made. */
    j = e200_fsjob_new(E200_FSJOB_COPY, &again_fs, &again_fs2, s, 1, at("dst/new/deeper"), false);
    CHECK_EQ(run_waiting(j, 1 << 20, NULL), E200_FSJOB_FAILED);
    CHECK_EQ(e200_fsjob_error(j, NULL, NULL), E200_FS_MISSING);
    e200_fsjob_free(j);
    j = e200_fsjob_new(E200_FSJOB_COPY, &again_fs, &again_fs2, s, 1, at("dst/new/deeper"), false);
    e200_fsjob_make_target(j);
    CHECK_EQ(run_waiting(j, 1 << 20, NULL), E200_FSJOB_DONE);
    e200_fsjob_free(j);
    CHECK(same_bytes("src/sub/big.bin", "dst/new/deeper/src/sub/big.bin"));

    /* Stopped after each step in turn: never a partial file, and the old
     * file there stays or is replaced whole. */
    rm_tree(at("dst"));
    mkdir(at("dst"), 0777);
    int total = 0;
    for (int k = 1;; k++) {
        rm_tree(at("dst"));
        mkdir(at("dst"), 0777);
        mkdir(at("dst/src"), 0777);
        put_file("dst/src/a.md", "previous");
        j = e200_fsjob_new(E200_FSJOB_COPY, &again_fs, &again_fs2, s, 1, at("dst"), false);
        e200_fsjob_options(j, false, true);
        e200_fsjob_state stt = E200_FSJOB_SCANNING;
        for (int i = 0; i < k && (stt == E200_FSJOB_SCANNING || stt == E200_FSJOB_RUNNING); i++)
            stt = e200_fsjob_step(j, 40000);
        bool finished = stt == E200_FSJOB_DONE;
        e200_fsjob_cancel(j);
        e200_fsjob_free(j);
        memo_drop();
        CHECK(no_parts("dst"));
        const char *a = read_file("dst/src/a.md");
        CHECK(strcmp(a, "previous") == 0 || strcmp(a, "alpha") == 0);
        if (exists("dst/src/sub/big.bin")) CHECK(same_bytes("src/sub/big.bin", "dst/src/sub/big.bin"));
        total = k;
        if (finished || k > 400) break;
    }
    CHECK(total > 30 && total <= 400);

    /* Move across, and Delete, through AGAIN. */
    rm_tree(at("dst"));
    mkdir(at("dst"), 0777);
    j = e200_fsjob_new(E200_FSJOB_MOVE, &again_fs, &again_fs2, s, 1, at("dst"), false);
    CHECK_EQ(run_waiting(j, 1 << 20, NULL), E200_FSJOB_DONE);
    e200_fsjob_free(j);
    CHECK(!exists("src"));
    CHECK_EQ(strcmp(read_file("dst/src/sub/深い/日本語メモ.md"), "# メモ\n"), 0);
    snprintf(dst_path, sizeof dst_path, "%s", at("dst/src"));
    const char *d[1] = {dst_path};
    j = e200_fsjob_new(E200_FSJOB_DELETE, &again_fs, NULL, d, 1, NULL, false);
    CHECK_EQ(run_waiting(j, 1, NULL), E200_FSJOB_DONE);
    e200_fsjob_free(j);
    CHECK(!exists("dst/src"));
}

/* ---- The app ---------------------------------------------------------------- */

static void press(void *self, const e200_host_app *app, e200_key key, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {key, ch, mods};
    app->key(self, &ev);
}

static void type(e200_filer_app *a, const char *s)
{
    for (; *s; s++) press(a, &e200_filer_host_app, E200_KEY_CHAR, (uint32_t)(unsigned char)*s, 0);
}

static void finish(e200_filer_app *a)
{
    uint64_t now = 1000;
    for (int i = 0; i < 10000 && e200_filer_host_app.wants_tick(a); i++)
        e200_filer_host_app.tick(a, now += 20, false);
}

static const char *chosen(e200_filer_app *a)
{
    return e200_filer_name(&a->pane[a->active], a->pane[a->active].sel);
}

static void test_app(void)
{
    fresh();
    mkdir(at("notes"), 0777);
    put_file("notes/one.md", "one\n");
    put_file("notes/two.txt", "two\n");
    put_file("Home.md", "home\n");

    e200_display_profile prof;
    CHECK(e200_profile_parse("640x200", &prof));
    static e200_app ed;
    CHECK(e200_app_open(&ed, &prof, root, at("Home.md")));
    static e200_filer_app a;
    e200_host host;
    e200_host_init(&host);
    e200_host_add(&host, &e200_editor_host_app, &ed);
    int fi = e200_host_add(&host, &e200_filer_host_app, &a);
    e200_filer_app_init(&a, &prof, &host, root);
    e200_host_show(&host, fi); /* reads the directories */
    CHECK_EQ(a.pane[0].count, 2);

    /* Into notes, tag both files, copy them to the other window (the
     * root) with F2 and F10. */
    e200_fb fb;
    static uint8_t px[E200_FB_BYTES(640, 200)];
    e200_fb_init(&fb, px, sizeof px, 640, 200);
    press(&a, &e200_filer_host_app, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(strcmp(a.pane[0].rel, "notes"), 0);
    e200_filer_host_app.render(&a, &fb);
    type(&a, "t");
    CHECK_EQ(strcmp(chosen(&a), "two.txt"), 0);
    type(&a, "o");
    CHECK_EQ(strcmp(chosen(&a), "one.md"), 0);
    press(&a, &e200_filer_host_app, E200_KEY_HOME, 0, 0);
    press(&a, &e200_filer_host_app, E200_KEY_DOWN, 0, 0);
    type(&a, "  ");
    CHECK_EQ(e200_filer_tagged(&a.pane[0]), 2);
    press(&a, &e200_filer_host_app, E200_KEY_F2, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_DIALOG);
    CHECK_EQ(strcmp(e200_dialog_text(&a.dlg, 1), "/"), 0);
    e200_filer_host_app.render(&a, &fb);
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_JOB);
    e200_filer_host_app.render(&a, &fb);
    finish(&a);
    CHECK_EQ(a.mode, E200_FILER_MAIN);
    CHECK_EQ(strcmp(read_file("one.md"), "one\n"), 0);
    CHECK_EQ(strcmp(read_file("two.txt"), "two\n"), 0);
    CHECK_EQ(e200_filer_tagged(&a.pane[0]), 0);
    CHECK_EQ(a.pane[1].count, 4); /* the other window shows them */

    /* Again: the question about a file there; No. */
    press(&a, &e200_filer_host_app, E200_KEY_F2, 0, 0);
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    finish(&a);
    CHECK_EQ(a.mode, E200_FILER_DIALOG);
    e200_filer_host_app.render(&a, &fb);
    press(&a, &e200_filer_host_app, E200_KEY_F6, 0, 0); /* No */
    finish(&a);
    CHECK_EQ(a.mode, E200_FILER_MAIN);

    /* Copy to a directory that is not there: made after asking. */
    press(&a, &e200_filer_host_app, E200_KEY_F2, 0, 0);
    type(&a, "/new/place/");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_DIALOG);
    press(&a, &e200_filer_host_app, E200_KEY_F3, 0, 0); /* Yes */
    finish(&a);
    CHECK(exists("new/place/one.md") || exists("new/place/two.txt"));

    /* Rename through the menu, then Delete with Del and F10. */
    press(&a, &e200_filer_host_app, E200_KEY_CHAR, 'f', E200_MOD_ALT);
    CHECK_EQ(a.mode, E200_FILER_MENU);
    type(&a, "n");
    CHECK_EQ(a.mode, E200_FILER_DIALOG);
    const char *was = chosen(&a);
    char old[64];
    snprintf(old, sizeof old, "%s", was);
    type(&a, "renamed.txt");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK_EQ(strcmp(chosen(&a), "renamed.txt"), 0);
    char gone[80];
    snprintf(gone, sizeof gone, "notes/%s", old);
    CHECK(!exists(gone));
    press(&a, &e200_filer_host_app, E200_KEY_DELETE, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_DIALOG);
    press(&a, &e200_filer_host_app, E200_KEY_ENTER, 0, 0); /* Cancel has the focus */
    CHECK(exists("notes/renamed.txt"));
    press(&a, &e200_filer_host_app, E200_KEY_DELETE, 0, 0);
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    finish(&a);
    CHECK(!exists("notes/renamed.txt"));
    CHECK_EQ(strcmp(a.msg, "Deleted 1 file"), 0);

    /* Create Dir with a path; Goto; the filter. */
    press(&a, &e200_filer_host_app, E200_KEY_CHAR, 'f', E200_MOD_ALT);
    type(&a, "t"); /* Create Dir: Filer's Alt F T */
    type(&a, "a/b");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK(exists("notes/a/b"));
    CHECK_EQ(strcmp(chosen(&a), "a"), 0);
    press(&a, &e200_filer_host_app, E200_KEY_F5, 0, 0);
    type(&a, "/notes/a/b");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK_EQ(strcmp(a.pane[0].rel, "notes/a/b"), 0);
    press(&a, &e200_filer_host_app, E200_KEY_F5, 0, 0);
    type(&a, "/../x");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_DIALOG); /* an error: not on the card */
    press(&a, &e200_filer_host_app, E200_KEY_ENTER, 0, 0);
    press(&a, &e200_filer_host_app, E200_KEY_ESC, 0, 0);
    press(&a, &e200_filer_host_app, E200_KEY_ESC, 0, 0);
    CHECK_EQ(strcmp(a.pane[0].rel, "notes"), 0);
    press(&a, &e200_filer_host_app, E200_KEY_F4, 0, 0);
    type(&a, "*.md");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.pane[0].count, 3); /* .., a, one.md */

    /* File View of a note's text, then Enter opens the note in Notes. */
    type(&a, "o");
    press(&a, &e200_filer_host_app, E200_KEY_F8, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_VIEW);
    e200_filer_host_app.render(&a, &fb);
    CHECK(a.view_nlines >= 1);
    press(&a, &e200_filer_host_app, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_MAIN);
    e200_key_event enter = {E200_KEY_ENTER, 0, 0};
    e200_host_handle_key(&host, &enter);
    CHECK_EQ(host.front, 0);
    CHECK(strstr(ed.path, "notes/one.md") != NULL);

    /* Two windows and one; the other window. */
    e200_host_show(&host, fi);
    bool split = a.split;
    press(&a, &e200_filer_host_app, E200_KEY_F7, 0, 0);
    CHECK(a.split != split);
    press(&a, &e200_filer_host_app, E200_KEY_TAB, 0, 0);
    CHECK_EQ(a.active, 1);
    e200_filer_host_app.render(&a, &fb);

    /* Ctrl+Q closes. */
    e200_key_event q = {E200_KEY_CHAR, 'q', E200_MOD_CTRL};
    CHECK_EQ(e200_filer_host_app.key(&a, &q), E200_HOST_EXIT);
    e200_filer_app_close(&a);
    e200_app_close(&ed);
}

/* A narrow screen: F7 shows the other window in place of this one. */
static void test_narrow(void)
{
    fresh();
    put_file("x.md", "x");
    {
        FILE *f = fopen(at("long.txt"), "wb");
        for (int i = 0; f && i < 200; i++) fprintf(f, "line %d\n", i);
        if (f) fclose(f);
    }
    e200_display_profile prof;
    CHECK(e200_profile_parse("320x240", &prof));
    static e200_filer_app a;
    e200_filer_app_init(&a, &prof, NULL, root);
    e200_filer_host_app.shown(&a);
    e200_fb fb;
    static uint8_t px[E200_FB_BYTES(320, 240)];
    e200_fb_init(&fb, px, sizeof px, 320, 240);
    e200_filer_host_app.render(&a, &fb);
    CHECK(a.narrow);
    /* PgDn straight after F8, before File View is drawn, still pages. */
    type(&a, "l");
    press(&a, &e200_filer_host_app, E200_KEY_F8, 0, 0);
    press(&a, &e200_filer_host_app, E200_KEY_PAGE_DOWN, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_VIEW);
    CHECK(a.view_top > 0);
    press(&a, &e200_filer_host_app, E200_KEY_ESC, 0, 0);
    press(&a, &e200_filer_host_app, E200_KEY_F7, 0, 0);
    CHECK_EQ(a.active, 1);
    /* Enter on a note with no host to open it: File View. */
    press(&a, &e200_filer_host_app, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_VIEW);
    e200_filer_host_app.render(&a, &fb);
    e200_filer_app_close(&a);
}


/* ---- 19b: the tree, Backup's options, Text Search ----------------------- */

static void test_tree(void)
{
    fresh();
    mkdir(at("a"), 0777);
    mkdir(at("a/b"), 0777);
    mkdir(at("a/b/c"), 0777);
    mkdir(at("a/b/c/d"), 0777); /* below the third level: "more" on c */
    mkdir(at("a/b2"), 0777);
    mkdir(at("Z"), 0777);
    mkdir(at(".hid"), 0777);
    put_file("a/file.md", "x");
    e200_filer_opts o;
    e200_filer_opts_init(&o);
    e200_filer_pane p;
    e200_filer_pane_init(&p, &e200_fs_local, root);
    p.tree = true;
    CHECK_EQ(e200_filer_read(&p, &o, NULL), E200_FS_OK);
    const char *want[] = {"a", "a/b", "a/b/c", "a/b2", "Z"};
    const int level[] = {0, 1, 2, 1, 0};
    CHECK_EQ(p.count, 5);
    for (size_t i = 0; i < 5 && i < p.count; i++) {
        CHECK_EQ(strcmp(e200_filer_name(&p, i), want[i]), 0);
        CHECK_EQ(p.items[i].level, level[i]);
    }
    CHECK(p.items[2].more);
    CHECK(!p.items[1].more);
    CHECK_EQ(strcmp(e200_filer_base(&p, 2), "c"), 0);
    char rel[E200_PATH_MAX];
    CHECK(e200_filer_entry_rel(&p, 2, rel, sizeof rel) && !strcmp(rel, "a/b/c"));
    /* Into a, as Enter does: the tree from there, ".." first. */
    CHECK_EQ(e200_filer_go(&p, &o, "a", NULL), E200_FS_OK);
    CHECK(p.items[0].up);
    CHECK_EQ(strcmp(e200_filer_name(&p, 1), "b"), 0);
    CHECK(e200_filer_entry_rel(&p, 0, rel, sizeof rel) && !strcmp(rel, "a"));
    CHECK(e200_filer_seek(&p, "b2", 0));
    CHECK_EQ(strcmp(e200_filer_name(&p, p.sel), "b2"), 0);
    e200_filer_pane_free(&p);
}

static void test_backup_options(void)
{
    fresh();
    mkdir(at("src"), 0777);
    mkdir(at("bak"), 0777);
    put_file("src/same.md", "same");
    put_file("src/new.md", "new");
    put_file("src/changed.md", "changed!");
    put_file("bak/same.md", "same");
    put_file("bak/changed.md", "old");
    put_file("src/.x" E200_FILER_PART, "never copied");
    struct utimbuf t = {1600000000, 1600000000};
    utime(at("src/same.md"), &t);
    utime(at("bak/same.md"), &t);
    const char *list[] = {at("src/same.md"), at("src/new.md"), at("src/changed.md")};
    e200_fsjob *j = e200_fsjob_new(E200_FSJOB_COPY, &e200_fs_local, NULL, list, 3, at("bak"), false);
    e200_fsjob_options(j, true, false);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_ASK_REPLACE); /* changed.md, not overwrite */
    CHECK_EQ(strcmp(e200_fsjob_asking(j), "changed.md"), 0);
    e200_fsjob_answer(j, E200_FSJOB_YES);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_DONE);
    CHECK_EQ(e200_fsjob_unchanged(j), 1);
    e200_fsjob_free(j);
    CHECK_EQ(strcmp(read_file("bak/changed.md"), "changed!"), 0);
    CHECK_EQ(strcmp(read_file("bak/new.md"), "new"), 0);

    /* Overwrite: no question. A directory's copy leaves a stray
     * temporary file behind. */
    put_file("bak/changed.md", "old again");
    const char *dir[] = {at("src")};
    j = e200_fsjob_new(E200_FSJOB_COPY, &e200_fs_local, NULL, dir, 1, at("bak"), false);
    e200_fsjob_options(j, false, true);
    CHECK_EQ(run(j, 1 << 20), E200_FSJOB_DONE);
    e200_fsjob_free(j);
    CHECK(!exists("bak/src/.x" E200_FILER_PART));
    CHECK(exists("bak/src/same.md"));
}

static void test_search(void)
{
    fresh();
    mkdir(at("d"), 0777);
    mkdir(at("d/sub"), 0777);
    put_file("d/a.md", "nothing here");
    put_file("d/b.txt", "The Quick fox");
    put_file("d/sub/c.md", "quick, but below"); /* not searched */
    put_file("d/.h.md", "quick but hidden");
    /* The text across two blocks of 4096. */
    FILE *f = fopen(at("d/big.md"), "wb");
    for (int i = 0; f && i < 4093; i++) fputc('x', f);
    if (f) {
        fputs("QUICK", f);
        fclose(f);
    }
    e200_filer_search *s = e200_filer_search_new(&e200_fs_local, at("d"), "quick", "*", false);
    CHECK(s != NULL);
    if (!s) return;
    int guard = 0;
    while (e200_filer_search_step(s, 100) && ++guard < 10000) {}
    size_t total;
    CHECK_EQ(e200_filer_search_done(s, &total, NULL), 3);
    CHECK_EQ(total, 3);
    CHECK_EQ(e200_filer_search_hits(s), 2);
    CHECK_EQ(strcmp(e200_filer_search_hit(s, 0), "b.txt"), 0);
    CHECK_EQ(strcmp(e200_filer_search_hit(s, 1), "big.md"), 0);
    e200_filer_search_free(s);
    s = e200_filer_search_new(&e200_fs_local, at("d"), "quick", "*.md", true);
    while (s && e200_filer_search_step(s, 1 << 20)) {}
    CHECK(s && e200_filer_search_hits(s) == 2); /* .h.md and big.md */
    e200_filer_search_free(s);
    CHECK(e200_filer_search_new(&e200_fs_local, at("d"), "", "*", false) == NULL);
}

static void test_app_19b(void)
{
    fresh();
    mkdir(at("notes"), 0777);
    mkdir(at("notes/old"), 0777);
    mkdir(at("pics"), 0777);
    put_file("notes/fox.md", "the quick fox\n");
    put_file("notes/old/dog.md", "lazy dog\n");
    e200_display_profile prof;
    CHECK(e200_profile_parse("640x200", &prof));
    static e200_filer_app a;
    e200_filer_app_init(&a, &prof, NULL, root);
    e200_filer_host_app.shown(&a);
    e200_fb fb;
    static uint8_t px[E200_FB_BYTES(640, 200)];
    e200_fb_init(&fb, px, sizeof px, 640, 200);
    e200_filer_host_app.render(&a, &fb);

    /* F9: the tree; F8: Sync, the other window follows. */
    press(&a, &e200_filer_host_app, E200_KEY_F9, 0, 0);
    CHECK(a.pane[0].tree);
    CHECK_EQ(a.pane[0].count, 3); /* notes, notes/old, pics */
    press(&a, &e200_filer_host_app, E200_KEY_F8, 0, 0);
    CHECK(a.sync);
    CHECK_EQ(strcmp(a.pane[1].rel, "notes"), 0);
    press(&a, &e200_filer_host_app, E200_KEY_DOWN, 0, 0);
    CHECK_EQ(strcmp(a.pane[1].rel, "notes/old"), 0);
    e200_filer_host_app.render(&a, &fb);
    press(&a, &e200_filer_host_app, E200_KEY_F9, 0, 0); /* not while synced */
    CHECK(a.pane[0].tree);
    press(&a, &e200_filer_host_app, E200_KEY_F8, 0, 0);
    CHECK(!a.sync);
    /* Enter goes into notes, still a tree; F9 back to the list. */
    press(&a, &e200_filer_host_app, E200_KEY_HOME, 0, 0);
    press(&a, &e200_filer_host_app, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(strcmp(a.pane[0].rel, "notes"), 0);
    CHECK(a.pane[0].tree);
    press(&a, &e200_filer_host_app, E200_KEY_F9, 0, 0);
    CHECK(!a.pane[0].tree);
    CHECK_EQ(a.pane[0].count, 3); /* .., old, fox.md */

    /* Text Search in notes. */
    press(&a, &e200_filer_host_app, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    type(&a, "e");
    CHECK_EQ(a.mode, E200_FILER_DIALOG);
    type(&a, "QUICK");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_SEARCH);
    e200_filer_host_app.render(&a, &fb);
    finish(&a);
    CHECK_EQ(a.mode, E200_FILER_RESULTS);
    e200_filer_host_app.render(&a, &fb);
    press(&a, &e200_filer_host_app, E200_KEY_F8, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_VIEW);
    press(&a, &e200_filer_host_app, E200_KEY_ESC, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_RESULTS);
    press(&a, &e200_filer_host_app, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_MAIN);
    CHECK_EQ(strcmp(chosen(&a), "fox.md"), 0);
    /* Nothing found: Filer's Information box. */
    press(&a, &e200_filer_host_app, E200_KEY_CHAR, 'o', E200_MOD_ALT);
    type(&a, "e");
    type(&a, "zebra");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    finish(&a);
    CHECK_EQ(a.mode, E200_FILER_DIALOG);
    CHECK_EQ(strcmp(a.line[0], "No matching text string found"), 0);
    press(&a, &e200_filer_host_app, E200_KEY_ENTER, 0, 0);

    /* Backup of notes to /bak, made after asking; again with Modified
     * files only: nothing copied. */
    press(&a, &e200_filer_host_app, E200_KEY_CHAR, 'f', E200_MOD_ALT);
    type(&a, "b");
    CHECK_EQ(a.mode, E200_FILER_DIALOG);
    type(&a, "/bak");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_DIALOG); /* Create Destination */
    press(&a, &e200_filer_host_app, E200_KEY_F3, 0, 0);
    finish(&a);
    CHECK_EQ(strcmp(read_file("bak/fox.md"), "the quick fox\n"), 0);
    CHECK_EQ(strcmp(read_file("bak/old/dog.md"), "lazy dog\n"), 0);
    press(&a, &e200_filer_host_app, E200_KEY_CHAR, 'f', E200_MOD_ALT);
    type(&a, "b");
    type(&a, "/bak");
    press(&a, &e200_filer_host_app, E200_KEY_CHAR, 'm', E200_MOD_ALT); /* Modified only */
    CHECK(a.dlg.checked[4]);
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    finish(&a);
    CHECK_EQ(a.mode, E200_FILER_MAIN);
    CHECK_EQ(strcmp(a.msg, "Backed up 0, 2 unchanged"), 0);
    /* Into itself is refused. */
    press(&a, &e200_filer_host_app, E200_KEY_CHAR, 'f', E200_MOD_ALT);
    type(&a, "b");
    type(&a, "old/x");
    press(&a, &e200_filer_host_app, E200_KEY_F10, 0, 0);
    CHECK_EQ(a.mode, E200_FILER_DIALOG);
    CHECK_EQ(strcmp(a.line[0], "Cannot back up into itself"), 0);
    press(&a, &e200_filer_host_app, E200_KEY_ENTER, 0, 0);
    e200_filer_app_close(&a);
}

/* ---- Notes on a server (19g) ----------------------------------------------- */

/* Tick until an event (or nothing more to do). */
static e200_rnote_event rn_run(e200_rnote *r, const e200_fs *fs, const char *host,
                               const char **path, const char **text)
{
    for (int i = 0; i < 100000; i++) {
        e200_rnote_event ev = e200_rnote_tick(r, fs, host, path, text);
        if (ev != E200_RNOTE_EV_NONE) return ev;
        if (!e200_rnote_busy(r) && (!fs || !e200_rnote_waiting(r, host))) return ev;
    }
    return E200_RNOTE_EV_NONE;
}

static bool copy_is(const char *copy, const char *text)
{
    FILE *f = fopen(copy, "rb");
    if (!f) return false;
    char buf[256];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    return strcmp(buf, text) == 0;
}

static void write_copy(const char *copy, const char *text)
{
    FILE *f = fopen(copy, "wb");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

static int count_conflicts(const char *rel_dir)
{
    DIR *d = opendir(at(rel_dir));
    int n = 0;
    struct dirent *de;
    while (d && (de = readdir(d)) != NULL) n += strstr(de->d_name, "(conflict ") != NULL;
    if (d) closedir(d);
    return n;
}

static bool g_editing;
static bool fake_editing(void *ctx, const char *path)
{
    (void)ctx;
    (void)path;
    return g_editing;
}

static void test_rnote(void)
{
    fresh();
    char card[512], rp[512], copy[512], host[64], back[512];
    snprintf(card, sizeof card, "%s", at("card"));
    mkdir(card, 0777);
    mkdir(at("srv"), 0777);
    mkdir(at("srv/ノート"), 0777);
    put_file("srv/ノート/日記.md", "one\n");
    struct utimbuf t = {1600000000, 1600000000};
    utime(at("srv/ノート/日記.md"), &t);
    snprintf(rp, sizeof rp, "%s", at("srv/ノート/日記.md"));

    /* Paths: the host as a folder FAT takes, and back. */
    e200_rnote_host_dir("me@box:2222", host, sizeof host);
    CHECK(strcmp(host, "me@box_2222") == 0);
    CHECK(e200_rnote_copy_path(card, "me@box:2222", rp, copy, sizeof copy));
    CHECK(strstr(copy, "/.esp200/remote/me@box_2222/") != NULL);
    CHECK(e200_rnote_parse(card, copy, host, sizeof host, back, sizeof back));
    CHECK(strcmp(host, "me@box_2222") == 0);
    CHECK(strcmp(back, rp) == 0);
    CHECK(!e200_rnote_parse(card, at("card/a.md"), NULL, 0, NULL, 0));
    char cp[512];
    e200_rnote_conflict_path("/d/a.md", 0, cp, sizeof cp);
    CHECK(strncmp(cp, "/d/a (conflict 19", 17) == 0 && strcmp(cp + strlen(cp) - 4, ").md") == 0);
    e200_rnote_conflict_path("/d/README", 0, cp, sizeof cp);
    CHECK(strncmp(cp, "/d/README (conflict ", 20) == 0 && cp[strlen(cp) - 1] == ')');

    /* Opening: fetched, with the server's time; the state file has the base. */
    e200_rnote *r = e200_rnote_new(card);
    const char *path = NULL, *text = NULL;
    CHECK(e200_rnote_fetch(r, "box", rp));
    CHECK(!e200_rnote_fetch(r, "box", rp)); /* one at a time */
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_OPEN);
    CHECK(e200_rnote_copy_path(card, "box", rp, copy, sizeof copy));
    CHECK(strcmp(path, copy) == 0);
    CHECK(copy_is(copy, "one\n"));
    struct stat st;
    CHECK(stat(copy, &st) == 0 && st.st_mtime == 1600000000);
    e200_rnote_meta m;
    CHECK(e200_rnote_meta_read(copy, &m));
    CHECK(m.size == 4 && m.mtime == 1600000000 && !m.unsent && !m.conflict[0]);
    CHECK_EQ(e200_rnote_state_of(r, copy), E200_RNOTE_SENT);
    CHECK_EQ(e200_rnote_state_of(r, at("card/other.md")), E200_RNOTE_NOT);

    /* Opening again with the server's note unchanged: the copy as it is
     * (here made to differ, to see that nothing was fetched). */
    write_copy(copy, "kept\n");
    CHECK(e200_rnote_fetch(r, "box", rp));
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_OPEN);
    CHECK(copy_is(copy, "kept\n"));

    /* A save while not connected stays unsent, across a restart too. */
    write_copy(copy, "two\n");
    e200_rnote_saved(r, copy);
    CHECK_EQ(e200_rnote_state_of(r, copy), E200_RNOTE_UNSENT);
    CHECK(e200_rnote_queued(r, copy));
    CHECK_EQ(rn_run(r, NULL, "", &path, &text), E200_RNOTE_EV_NONE);
    CHECK(strcmp(read_file("srv/ノート/日記.md"), "one\n") == 0);
    e200_rnote_free(r);
    r = e200_rnote_new(card);
    CHECK(!e200_rnote_queued(r, copy));
    CHECK_EQ(e200_rnote_state_of(r, copy), E200_RNOTE_UNSENT); /* from the card */
    e200_rnote_free(r);
    r = e200_rnote_new(card);
    /* Connected to another host: nothing for it. */
    e200_rnote_connected(r, "other");
    CHECK_EQ(rn_run(r, &again_fs, "other", &path, &text), E200_RNOTE_EV_NONE);
    CHECK(strcmp(read_file("srv/ノート/日記.md"), "one\n") == 0);
    /* Opening it while unsent keeps the changes. */
    CHECK(e200_rnote_fetch(r, "box", rp));
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_OPEN);
    CHECK(copy_is(copy, "two\n"));
    e200_rnote_free(r);
    r = e200_rnote_new(card);
    /* The connect finds it on the card and sends it. */
    e200_rnote_connected(r, "box");
    CHECK(e200_rnote_waiting(r, "box"));
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_SENT);
    CHECK(strcmp(path, copy) == 0);
    CHECK(strcmp(read_file("srv/ノート/日記.md"), "two\n") == 0);
    CHECK(stat(at("srv/ノート/日記.md"), &st) == 0);
    CHECK(e200_rnote_meta_read(copy, &m));
    CHECK(m.size == 4 && m.mtime == st.st_mtime && !m.unsent);
    CHECK_EQ(e200_rnote_state_of(r, copy), E200_RNOTE_SENT);
    CHECK(!e200_rnote_waiting(r, "box"));
    CHECK(no_parts("srv"));

    /* A save while connected goes at once. */
    write_copy(copy, "three\n");
    e200_rnote_saved(r, copy);
    CHECK(e200_rnote_waiting(r, "box"));
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_SENT);
    CHECK(strcmp(read_file("srv/ノート/日記.md"), "three\n") == 0);

    /* Changed on the server meanwhile: left alone, the changes beside it. */
    put_file("srv/ノート/日記.md", "theirs\n");
    struct utimbuf t2 = {1700000000, 1700000000};
    utime(at("srv/ノート/日記.md"), &t2);
    write_copy(copy, "mine\n");
    e200_rnote_saved(r, copy);
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_CONFLICT);
    CHECK(strstr(text, "日記 (conflict ") == text);
    CHECK(strcmp(read_file("srv/ノート/日記.md"), "theirs\n") == 0);
    CHECK_EQ(count_conflicts("srv/ノート"), 1);
    char conflict_rel[600];
    snprintf(conflict_rel, sizeof conflict_rel, "srv/ノート/%s", text);
    CHECK(strcmp(read_file(conflict_rel), "mine\n") == 0);
    CHECK_EQ(e200_rnote_state_of(r, copy), E200_RNOTE_CONFLICT);
    /* Later saves go to the same copy beside it. */
    write_copy(copy, "mine again\n");
    e200_rnote_saved(r, copy);
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_CONFLICT);
    CHECK_EQ(count_conflicts("srv/ノート"), 1);
    CHECK(strcmp(read_file(conflict_rel), "mine again\n") == 0);
    CHECK(strcmp(read_file("srv/ノート/日記.md"), "theirs\n") == 0);
    /* Opening the note from the server again takes the server's. */
    CHECK(e200_rnote_fetch(r, "box", rp));
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_OPEN);
    CHECK(copy_is(copy, "theirs\n"));
    CHECK_EQ(e200_rnote_state_of(r, copy), E200_RNOTE_SENT);

    /* Unsaved changes in the editor: opening again fetches nothing. */
    put_file("srv/ノート/日記.md", "newer\n");
    struct utimbuf t3 = {1710000000, 1710000000};
    utime(at("srv/ノート/日記.md"), &t3);
    e200_rnote_set_editing(r, fake_editing, NULL);
    g_editing = true;
    CHECK(e200_rnote_fetch(r, "box", rp));
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_OPEN);
    CHECK(copy_is(copy, "theirs\n"));
    g_editing = false;

    /* Deleted on the server: the changes go beside where it was. */
    remove(at("srv/ノート/日記.md"));
    write_copy(copy, "orphan\n");
    e200_rnote_saved(r, copy);
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_CONFLICT);
    CHECK(!exists("srv/ノート/日記.md"));
    CHECK_EQ(count_conflicts("srv/ノート"), 2);

    /* A note that is not there fails to open; disconnecting stops an
     * opening. */
    CHECK(e200_rnote_fetch(r, "box", at("srv/none.md")));
    CHECK_EQ(rn_run(r, &again_fs, "box", &path, &text), E200_RNOTE_EV_FAILED);
    CHECK(strcmp(text, e200_fs_err_text(E200_FS_MISSING)) == 0);
    CHECK(e200_rnote_fetch(r, "box", rp));
    e200_rnote_disconnected(r);
    CHECK(!e200_rnote_busy(r));
    CHECK(no_parts("card"));
    e200_rnote_free(r);
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    snprintf(root, sizeof root, "%s/e200filerXXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(root)) {
        perror("mkdtemp");
        return 1;
    }
    test_fs_local();
    test_pane();
    test_jobs();
    test_jobs_again();
    test_app();
    test_narrow();
    test_tree();
    test_backup_options();
    test_search();
    test_app_19b();
    test_rnote();
    rm_tree(root);
    return check_report("filer");
}
