/* The terminal app over the simulator's real SSH (libssh2), against a
 * private sshd that tests/ssh_live.sh starts on the local machine.
 *
 *   test_ssh_live PORT USER KEY LOCKED_KEY KNOWN_HOSTS FILES
 *
 * KEY has no passphrase; LOCKED_KEY has "open sesame". FILES is a folder
 * for SFTP to work in (the server runs as the same user, so its paths are
 * local ones). */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700 /* realpath */

#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "e200/fb.h"
#include "e200/filer_app.h"
#include "e200/ssh.h"
#include "e200/term_app.h"
#include "e200/utf8.h"
#include "sim.h"

static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static bool wait_mode(e200_term_app *ta, e200_term_app_mode mode)
{
    for (int i = 0; i < 1000; i++) {
        e200_term_app_tick(ta);
        if (ta->mode == mode) return true;
        sleep_ms(10);
    }
    fprintf(stderr, "mode is %d, wanted %d (%s)\n", (int)ta->mode, (int)mode, ta->msg);
    return false;
}

static bool screen_has(e200_term_app *ta, const char *text)
{
    for (int i = 0; i < 1000; i++) {
        e200_term_app_tick(ta);
        char all[16384];
        size_t n = 0;
        for (int y = 0; y < e200_term_rows(ta->term); y++) {
            for (int x = 0; x < e200_term_cols(ta->term); x++) {
                const e200_term_cell *c = e200_term_cell_at(ta->term, x, y);
                if (c->flags & E200_TERM_WIDE_TAIL) continue;
                if (n + 4 < sizeof all) n += (size_t)e200_utf8_encode(c->cp, all + n);
            }
            if (n + 1 < sizeof all) all[n++] = '\n';
        }
        all[n] = '\0';
        if (strstr(all, text)) return true;
        sleep_ms(10);
    }
    fprintf(stderr, "not on screen: %s\n", text);
    return false;
}

static void key(e200_term_app *ta, e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    e200_term_app_handle_key(ta, &ev);
}

static void type(e200_term_app *ta, const char *s)
{
    const char *p = s, *end = s + strlen(s);
    while (p < end) key(ta, E200_KEY_CHAR, e200_utf8_next(&p, end), 0);
}

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static e200_ssh_state wait_state(e200_ssh *h, e200_ssh_state want)
{
    e200_ssh_state st = e200_ssh_poll(h, NULL);
    for (int i = 0; i < 1000 && st != want; i++) {
        sleep_ms(10);
        st = e200_ssh_poll(h, NULL);
    }
    if (st != want) fprintf(stderr, "state is %d, wanted %d\n", (int)st, (int)want);
    return st;
}

static e200_sftp_req take(e200_ssh *h, unsigned id, void *out)
{
    e200_sftp_req r;
    memset(&r, 0, sizeof r);
    r.err = E200_FS_IO;
    CHECK(id != 0);
    for (int i = 0; id && i < 20000; i++) {
        if (e200_ssh_sftp_take(h, id, &r, out)) return r;
        struct timespec ts = {0, 500000L};
        nanosleep(&ts, NULL);
    }
    if (id) fprintf(stderr, "no answer to request %u\n", id);
    return r;
}

static unsigned send_req(e200_ssh *h, e200_sftp_op op, const char *path, const char *path2,
                         int handle, const void *data, size_t len)
{
    e200_sftp_req r;
    memset(&r, 0, sizeof r);
    r.op = op;
    snprintf(r.path, sizeof r.path, "%s", path ? path : "");
    snprintf(r.path2, sizeof r.path2, "%s", path2 ? path2 : "");
    r.handle = handle;
    r.len = len;
    return e200_ssh_sftp_send(h, &r, data);
}

static e200_sftp_req ask(e200_ssh *h, e200_sftp_op op, const char *path, const char *path2,
                         int handle, const void *data, size_t len, void *out)
{
    return take(h, send_req(h, op, path, path2, handle, data, len), out);
}

/* The entries of a remote directory as "name/" each, with "name//" for a
 * directory. Returns how many, or -1. */
static int list_names(e200_ssh *h, const char *dir, char *out, size_t cap)
{
    out[0] = '\0';
    e200_sftp_req r = ask(h, E200_SFTP_OPENDIR, dir, NULL, 0, NULL, 0, NULL);
    if (r.err != E200_FS_OK) return -1;
    int dh = r.handle, n = 0;
    for (;;) {
        r = ask(h, E200_SFTP_READDIR, NULL, NULL, dh, NULL, 0, NULL);
        if (r.err != E200_FS_OK || r.end) break;
        size_t used = strlen(out);
        snprintf(out + used, cap - used, "%s%s/", r.name, r.info.kind == E200_FS_DIR ? "/" : "");
        n++;
    }
    ask(h, E200_SFTP_CLOSE, NULL, NULL, dh, NULL, 0, NULL);
    return n;
}

/* Copy n bytes to DIR/NAME the way Filer will: under a temporary name,
 * then over the target, with writes sent ahead. */
static e200_fs_err upload(e200_ssh *h, const char *dir, const char *name,
                          const unsigned char *data, size_t n)
{
    char tmp[1100], path[1100];
    snprintf(tmp, sizeof tmp, "%s/.%s.e200part", dir, name);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    e200_sftp_req r = ask(h, E200_SFTP_OPEN_WRITE, tmp, NULL, 0, NULL, 0, NULL);
    if (r.err != E200_FS_OK) return r.err;
    int fh = r.handle;
    unsigned ids[E200_SFTP_QUEUE];
    int head = 0, tail = 0;
    e200_fs_err err = E200_FS_OK;
    for (size_t off = 0; off < n || head != tail;) {
        if (off < n && head - tail < E200_SFTP_QUEUE) {
            size_t len = n - off < E200_SFTP_DATA_MAX ? n - off : E200_SFTP_DATA_MAX;
            ids[head++ % E200_SFTP_QUEUE] =
                send_req(h, E200_SFTP_WRITE, NULL, NULL, fh, data + off, len);
            off += len;
            continue;
        }
        r = take(h, ids[tail++ % E200_SFTP_QUEUE], NULL);
        if (r.err != E200_FS_OK && err == E200_FS_OK) err = r.err;
    }
    r = ask(h, E200_SFTP_CLOSE, NULL, NULL, fh, NULL, 0, NULL);
    if (err == E200_FS_OK) err = r.err;
    if (err == E200_FS_OK) err = ask(h, E200_SFTP_REPLACE, tmp, path, 0, NULL, 0, NULL).err;
    return err;
}

/* Read a remote file into buf; returns its length or -1. */
static long download(e200_ssh *h, const char *path, unsigned char *buf, size_t cap)
{
    e200_sftp_req r = ask(h, E200_SFTP_OPEN_READ, path, NULL, 0, NULL, 0, NULL);
    if (r.err != E200_FS_OK) return -1;
    int fh = r.handle;
    size_t got = 0;
    bool ok = true;
    while (got < cap) {
        size_t want = cap - got < E200_SFTP_DATA_MAX ? cap - got : E200_SFTP_DATA_MAX;
        r = ask(h, E200_SFTP_READ, NULL, NULL, fh, NULL, want, buf + got);
        if (r.err != E200_FS_OK) ok = false;
        if (!ok || r.end) break;
        got += r.len;
    }
    ask(h, E200_SFTP_CLOSE, NULL, NULL, fh, NULL, 0, NULL);
    return ok ? (long)got : -1;
}

/* SFTP on the connection a terminal opened, then on its own. */
static void test_sftp(const char *target_text, const char *plain_key, const char *locked_key,
                      const char *known, const char *files, const e200_display_profile *profile)
{
    e200_ssh_target t;
    CHECK(e200_ssh_parse_target(target_text, &t));

    /* The terminal logs in with the locked key; Filer joins without a
     * question. */
    e200_term_app ta;
    e200_term_app_init(&ta, profile, sim_ssh(), target_text, locked_key, known);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    type(&ta, "open sesame");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_OPEN));
    e200_ssh *f = e200_ssh_new_sftp(sim_ssh(), &t, locked_key, known);
    CHECK(e200_ssh_same_connection(f, ta.ssh));
    CHECK_EQ(wait_state(f, E200_SSH_OPEN), E200_SSH_OPEN);

    e200_sftp_req r = ask(f, E200_SFTP_REALPATH, files, NULL, 0, NULL, 0, NULL);
    CHECK_EQ(r.err, E200_FS_OK);
    char dir[E200_SFTP_PATH_MAX];
    snprintf(dir, sizeof dir, "%s", r.name);
    r = ask(f, E200_SFTP_REALPATH, ".", NULL, 0, NULL, 0, NULL);
    CHECK(r.err == E200_FS_OK && r.name[0] == '/');

    /* Upload, list, download, rename and remove, with Japanese names. */
    const char *note = "# メモ\nこんにちは\n";
    CHECK_EQ(upload(f, dir, "日本語メモ.md", (const unsigned char *)note, strlen(note)),
             E200_FS_OK);
    char path[1100], path2[1100], names[2048];
    snprintf(path, sizeof path, "%s/sub", dir);
    CHECK_EQ(ask(f, E200_SFTP_MKDIR, path, NULL, 0, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_MKDIR, path, NULL, 0, NULL, 0, NULL).err, E200_FS_EXISTS);
    CHECK_EQ(list_names(f, dir, names, sizeof names), 2);
    CHECK(strstr(names, "日本語メモ.md/") != NULL);
    CHECK(strstr(names, "sub//") != NULL);
    snprintf(path, sizeof path, "%s/日本語メモ.md", dir);
    r = ask(f, E200_SFTP_STAT, path, NULL, 0, NULL, 0, NULL);
    CHECK(r.err == E200_FS_OK && r.info.kind == E200_FS_FILE && r.info.size == strlen(note));
    e200_sftp_req m;
    memset(&m, 0, sizeof m);
    m.op = E200_SFTP_SET_MTIME;
    snprintf(m.path, sizeof m.path, "%.*s", (int)sizeof m.path - 1, path);
    m.mtime = 1700000000;
    CHECK_EQ(take(f, e200_ssh_sftp_send(f, &m, NULL), NULL).err, E200_FS_OK);
    r = ask(f, E200_SFTP_STAT, path, NULL, 0, NULL, 0, NULL);
    CHECK(r.info.mtime == 1700000000);
    unsigned char back[256];
    long n = download(f, path, back, sizeof back);
    CHECK(n == (long)strlen(note) && memcmp(back, note, (size_t)n) == 0);

    /* Over an existing file: replaced, nothing left beside it. */
    const char *note2 = "second\n";
    CHECK_EQ(upload(f, dir, "日本語メモ.md", (const unsigned char *)note2, strlen(note2)),
             E200_FS_OK);
    n = download(f, path, back, sizeof back);
    CHECK(n == (long)strlen(note2) && memcmp(back, note2, (size_t)n) == 0);
    CHECK_EQ(list_names(f, dir, names, sizeof names), 2);

    /* A link is listed as one. */
    char link[1100];
    snprintf(link, sizeof link, "%s/link", dir);
    CHECK(symlink(path, link) == 0);
    r = ask(f, E200_SFTP_LSTAT, link, NULL, 0, NULL, 0, NULL);
    CHECK(r.err == E200_FS_OK && r.info.kind == E200_FS_LINK);
    r = ask(f, E200_SFTP_STAT, link, NULL, 0, NULL, 0, NULL);
    CHECK(r.err == E200_FS_OK && r.info.kind == E200_FS_FILE);
    CHECK_EQ(ask(f, E200_SFTP_REMOVE, link, NULL, 0, NULL, 0, NULL).err, E200_FS_OK);

    snprintf(path2, sizeof path2, "%s/sub/改名.md", dir);
    CHECK_EQ(ask(f, E200_SFTP_RENAME, path, path2, 0, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_STAT, path, NULL, 0, NULL, 0, NULL).err, E200_FS_MISSING);
    snprintf(path, sizeof path, "%s/sub", dir);
    CHECK_EQ(ask(f, E200_SFTP_RMDIR, path, NULL, 0, NULL, 0, NULL).err, E200_FS_NOT_EMPTY);
    /* A rename onto an existing name is refused. */
    CHECK_EQ(upload(f, dir, "other.md", (const unsigned char *)"x", 1), E200_FS_OK);
    snprintf(path, sizeof path, "%s/other.md", dir);
    CHECK_EQ(ask(f, E200_SFTP_RENAME, path, path2, 0, NULL, 0, NULL).err, E200_FS_EXISTS);
    CHECK_EQ(ask(f, E200_SFTP_REMOVE, path, NULL, 0, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_REMOVE, path2, NULL, 0, NULL, 0, NULL).err, E200_FS_OK);
    snprintf(path, sizeof path, "%s/sub", dir);
    CHECK_EQ(ask(f, E200_SFTP_RMDIR, path, NULL, 0, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_REMOVE, path, NULL, 0, NULL, 0, NULL).err, E200_FS_MISSING);
    snprintf(path, sizeof path, "%s/none/x", dir);
    CHECK_EQ(ask(f, E200_SFTP_OPEN_WRITE, path, NULL, 0, NULL, 0, NULL).err, E200_FS_MISSING);

    /* The shell still answers beside it. */
    type(&ta, "echo she''ll-ok");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(screen_has(&ta, "shell-ok"));

    /* 5 MB both ways, while the terminal is open. */
    size_t big = 5u * 1024 * 1024;
    unsigned char *data = malloc(big), *copy = malloc(big + 1);
    unsigned x = 12345;
    for (size_t i = 0; i < big; i++) {
        x = x * 1103515245u + 12345u;
        data[i] = (unsigned char)(x >> 16);
    }
    double t0 = now_s();
    CHECK_EQ(upload(f, dir, "big.bin", data, big), E200_FS_OK);
    double t1 = now_s();
    snprintf(path, sizeof path, "%s/big.bin", dir);
    n = download(f, path, copy, big + 1);
    double t2 = now_s();
    CHECK(n == (long)big && memcmp(data, copy, big) == 0);
    printf("5 MB over SFTP: up %.2f s, down %.2f s\n", t1 - t0, t2 - t1);
    CHECK_EQ(ask(f, E200_SFTP_REMOVE, path, NULL, 0, NULL, 0, NULL).err, E200_FS_OK);
    free(data);
    free(copy);

    /* The terminal goes; SFTP stays on the connection. */
    e200_term_app_close(&ta);
    sleep_ms(200);
    CHECK_EQ(e200_ssh_poll(f, NULL), E200_SSH_OPEN);
    CHECK_EQ(list_names(f, dir, names, sizeof names), 0);
    e200_ssh_free(f);

    /* SFTP alone, with the key that needs nothing typed. */
    f = e200_ssh_new_sftp(sim_ssh(), &t, plain_key, known);
    CHECK_EQ(wait_state(f, E200_SSH_OPEN), E200_SSH_OPEN);
    r = ask(f, E200_SFTP_STAT, dir, NULL, 0, NULL, 0, NULL);
    CHECK(r.err == E200_FS_OK && r.info.kind == E200_FS_DIR);
    e200_ssh_free(f);
}

/* ---- Filer's window on the server ---------------------------------------- */

static uint64_t filer_now;

static void fkey(e200_filer_app *fa, e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    e200_filer_host_app.key(fa, &ev);
}

static bool filer_wait(e200_filer_app *fa, bool (*cond)(e200_filer_app *))
{
    for (int i = 0; i < 1000; i++) {
        filer_now += 20;
        e200_filer_host_app.tick(fa, filer_now, true);
        if (cond(fa)) return true;
        sleep_ms(10);
    }
    fprintf(stderr, "Filer: mode %d, msg %s, line %s\n", (int)fa->mode, fa->msg, fa->line[0]);
    return false;
}

static bool f_on_server(e200_filer_app *fa)
{
    return fa->remote_pane >= 0 && !fa->rgo;
}

static bool f_settled(e200_filer_app *fa)
{
    return !fa->rgo;
}

static bool f_has(const e200_filer_pane *p, const char *name)
{
    for (size_t i = 0; i < p->count; i++)
        if (strcmp(e200_filer_name(p, i), name) == 0) return true;
    return false;
}

static void f_choose(e200_filer_pane *p, const char *name)
{
    for (size_t i = 0; i < p->count; i++)
        if (strcmp(e200_filer_name(p, i), name) == 0) p->sel = i;
}

/* The screen as a PBM in E200_SCREEN_DIR, when that is set, to look at. */
static void f_shot(e200_filer_app *fa, const e200_display_profile *profile, const char *name)
{
    const char *dir = getenv("E200_SCREEN_DIR");
    if (!dir) return;
    static uint8_t px[800 * 480 / 8];
    e200_fb fb;
    if (e200_fb_init(&fb, px, sizeof px, profile->width, profile->height) != 0) return;
    e200_filer_host_app.render(fa, &fb);
    char path[512];
    snprintf(path, sizeof path, "%s/%s.pbm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P4\n%d %d\n", fb.width, fb.height);
    for (int y = 0; y < fb.height; y++) fwrite(fb.bits + (size_t)y * fb.stride, 1, (size_t)(fb.width + 7) / 8, f);
    fclose(f);
}

/* Filer on the private sshd: Connect from the alias file, the window on
 * the server (its SFTP starts in FILES), moving about, F6, Disconnect. */
static void test_filer_live(const char *port, const char *user, const char *key_file,
                            const char *known, const char *files,
                            const e200_display_profile *profile)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/sub", files);
    CHECK(mkdir(path, 0755) == 0);
    snprintf(path, sizeof path, "%s/sub/日本語メモ.md", files);
    FILE *f = fopen(path, "w");
    if (f) {
        fputs("# メモ\n", f);
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/notes.txt", files);
    f = fopen(path, "w");
    if (f) {
        fputs("hello\n", f);
        fclose(f);
    }
    char aliases[1100], card[1100];
    snprintf(aliases, sizeof aliases, "%s.ssh_config", files);
    f = fopen(aliases, "w");
    if (!f) return;
    fprintf(f, "Host sshd\n  HostName 127.0.0.1\n  User %s\n  Port %s\n  IdentityFile %s\n", user,
            port, key_file);
    fclose(f);
    snprintf(card, sizeof card, "%s.card", files);
    mkdir(card, 0755);

    static e200_filer_app fa;
    e200_filer_app_init(&fa, profile, NULL, card);
    e200_filer_app_set_ssh(&fa, sim_ssh(), NULL, known, aliases);
    e200_filer_host_app.shown(&fa);
    fkey(&fa, E200_KEY_F10, 0, 0);
    CHECK_EQ(fa.mode, E200_FILER_CONNECT);
    fkey(&fa, E200_KEY_DOWN, 0, 0);
    f_shot(&fa, profile, "filer_connect");
    fkey(&fa, E200_KEY_ENTER, 0, 0);
    /* The host is known from the tests before, the key needs nothing
     * typed: straight in. */
    CHECK(filer_wait(&fa, f_on_server));
    e200_filer_pane *w = &fa.pane[0];
    char want[1100];
    e200_filer_shown_path(w, want, sizeof want);
    char real[4096];
    CHECK(realpath(files, real) != NULL && strcmp(want, real) == 0);
    CHECK(f_has(w, "sub") && f_has(w, "notes.txt"));
    f_shot(&fa, profile, "filer_remote");

    f_choose(w, "sub");
    fkey(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_wait(&fa, f_settled));
    CHECK(f_has(w, "日本語メモ.md"));
    f_shot(&fa, profile, "filer_remote_sub");
    fkey(&fa, E200_KEY_ESC, 0, 0);
    CHECK(filer_wait(&fa, f_settled));
    CHECK(strcmp(e200_filer_name(w, w->sel), "sub") == 0);

    /* F6 to the card and back. */
    fkey(&fa, E200_KEY_F6, 0, 0);
    CHECK(w->fs == &e200_fs_local);
    fkey(&fa, E200_KEY_F6, 0, 0);
    CHECK(filer_wait(&fa, f_on_server));
    CHECK(f_has(w, "sub"));

    fkey(&fa, E200_KEY_F10, 0, 0);
    CHECK(fa.remote == NULL && w->fs == &e200_fs_local);
    e200_filer_app_close(&fa);
    remove(aliases);
    rmdir(card);
    snprintf(path, sizeof path, "%s/sub/日本語メモ.md", files);
    remove(path);
    snprintf(path, sizeof path, "%s/sub", files);
    rmdir(path);
    snprintf(path, sizeof path, "%s/notes.txt", files);
    remove(path);
}

/* ---- Filer's jobs to and from the private sshd (step 19e) ------------------ */

static bool f_job_over(e200_filer_app *fa)
{
    return !fa->job && fa->mode == E200_FILER_MAIN && !fa->rgo && !fa->pend;
}

static void lj_file(const char *path, const char *text, long t)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fputs(text, f);
    fclose(f);
    struct timespec times[2] = {{t, 0}, {t, 0}};
    utimensat(AT_FDCWD, path, times, 0);
}

static bool lj_same(const char *a, const char *b)
{
    struct stat sa, sb;
    if (stat(a, &sa) != 0 || stat(b, &sb) != 0) return false;
    if (sa.st_size != sb.st_size || sa.st_mtime != sb.st_mtime) return false;
    FILE *x = fopen(a, "rb"), *y = fopen(b, "rb");
    bool same = x && y;
    while (same) {
        int c = fgetc(x), d = fgetc(y);
        if (c != d) same = false;
        if (c == EOF) break;
    }
    if (x) fclose(x);
    if (y) fclose(y);
    return same;
}

static void lj_rm(const char *path)
{
    DIR *d = opendir(path);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char p[1100];
            snprintf(p, sizeof p, "%s/%s", path, de->d_name);
            lj_rm(p);
        }
        closedir(d);
        rmdir(path);
    } else {
        unlink(path);
    }
}

static bool lj_no_parts(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return true;
    bool ok = true;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (strstr(de->d_name, ".e200part")) ok = false;
        char p[1100];
        snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
        struct stat st;
        if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode) && !lj_no_parts(p)) ok = false;
    }
    closedir(d);
    return ok;
}

/* A tree with Japanese names, up to the server, back down, compared; a
 * Backup twice, the second copying nothing. */
static void test_filer_jobs_live(const char *port, const char *user, const char *key_file,
                                 const char *known, const char *files,
                                 const e200_display_profile *profile)
{
    char card[700], p[1500], q[1500], aliases[1100];
    snprintf(card, sizeof card, "%s.card19e", files);
    lj_rm(card);
    mkdir(card, 0755);
    snprintf(p, sizeof p, "%s/メモ帳", card);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/メモ帳/日記", card);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/メモ帳/日記/今日.md", card);
    lj_file(p, "# 今日\n晴れ\n", 1600000000);
    snprintf(p, sizeof p, "%s/メモ帳/a.md", card);
    lj_file(p, "a\n", 1600000001);
    snprintf(p, sizeof p, "%s/メモ帳/big.bin", card);
    FILE *f = fopen(p, "wb");
    for (int i = 0; f && i < 2 * 1024 * 1024; i++) fputc((i * 131 + 3) & 0xFF, f);
    if (f) fclose(f);
    struct timespec times[2] = {{1600000002, 0}, {1600000002, 0}};
    utimensat(AT_FDCWD, p, times, 0);
    snprintf(p, sizeof p, "%s/back", card);
    mkdir(p, 0755);

    snprintf(aliases, sizeof aliases, "%s.ssh_config19e", files);
    f = fopen(aliases, "w");
    if (!f) return;
    fprintf(f, "Host sshd\n  HostName 127.0.0.1\n  User %s\n  Port %s\n  IdentityFile %s\n", user,
            port, key_file);
    fclose(f);

    static e200_filer_app fa;
    e200_filer_app_init(&fa, profile, NULL, card);
    e200_filer_app_set_ssh(&fa, sim_ssh(), NULL, known, aliases);
    e200_filer_host_app.shown(&fa);
    fkey(&fa, E200_KEY_F10, 0, 0);
    fkey(&fa, E200_KEY_DOWN, 0, 0);
    fkey(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_wait(&fa, f_on_server));
    e200_filer_pane *srv = &fa.pane[0], *loc = &fa.pane[1];

    /* Up. */
    fkey(&fa, E200_KEY_TAB, 0, 0);
    f_choose(loc, "メモ帳");
    fkey(&fa, E200_KEY_F2, 0, 0);
    fkey(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_wait(&fa, f_job_over));
    CHECK(f_has(srv, "メモ帳"));
    const char *rels[] = {"メモ帳/日記/今日.md", "メモ帳/a.md", "メモ帳/big.bin"};
    for (int i = 0; i < 3; i++) {
        snprintf(p, sizeof p, "%s/%s", card, rels[i]);
        snprintf(q, sizeof q, "%s/%s", files, rels[i]);
        CHECK(lj_same(p, q));
    }
    CHECK(lj_no_parts(files));

    /* Down, into back. */
    f_choose(loc, "back");
    fkey(&fa, E200_KEY_ENTER, 0, 0);
    fkey(&fa, E200_KEY_TAB, 0, 0);
    f_choose(srv, "メモ帳");
    fkey(&fa, E200_KEY_F2, 0, 0);
    fkey(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_wait(&fa, f_job_over));
    for (int i = 0; i < 3; i++) {
        snprintf(p, sizeof p, "%s/%s", card, rels[i]);
        snprintf(q, sizeof q, "%s/back/%s", card, rels[i]);
        CHECK(lj_same(p, q)); /* the round trip: the same bytes and times */
    }
    snprintf(p, sizeof p, "%s/back", card);
    CHECK(lj_no_parts(p));

    /* Backup of the card's メモ帳 to the server, twice. */
    fkey(&fa, E200_KEY_TAB, 0, 0);
    fkey(&fa, E200_KEY_ESC, 0, 0);
    CHECK(filer_wait(&fa, f_settled));
    f_choose(loc, "メモ帳");
    fkey(&fa, E200_KEY_ENTER, 0, 0);
    for (int round = 0; round < 2; round++) {
        fkey(&fa, E200_KEY_CHAR, 'f', E200_MOD_ALT);
        fkey(&fa, E200_KEY_CHAR, 'b', 0);
        fkey(&fa, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
        const char *dest = "backup/メモ帳";
        const char *s = dest, *end = dest + strlen(dest);
        while (s < end) fkey(&fa, E200_KEY_CHAR, e200_utf8_next(&s, end), 0);
        fkey(&fa, E200_KEY_CHAR, 'm', E200_MOD_ALT);
        fkey(&fa, E200_KEY_F10, 0, 0);
        CHECK(filer_wait(&fa, f_job_over));
        CHECK(strcmp(fa.msg, round ? "Backed up 0, 3 unchanged" : "Backed up 3 files") == 0);
        if (round == 0) {
            snprintf(p, sizeof p, "%s/メモ帳/big.bin", card);
            snprintf(q, sizeof q, "%s/backup/メモ帳/big.bin", files);
            CHECK(lj_same(p, q));
        }
    }

    /* Delete on the server. */
    fkey(&fa, E200_KEY_TAB, 0, 0);
    f_choose(srv, "メモ帳");
    fkey(&fa, E200_KEY_DELETE, 0, 0);
    fkey(&fa, E200_KEY_F10, 0, 0);
    CHECK(filer_wait(&fa, f_job_over));
    CHECK(!f_has(srv, "メモ帳"));
    snprintf(p, sizeof p, "%s/メモ帳", files);
    struct stat st;
    CHECK(stat(p, &st) != 0);

    fkey(&fa, E200_KEY_F10, 0, 0);
    e200_filer_app_close(&fa);
    remove(aliases);
    lj_rm(card);
    snprintf(p, sizeof p, "%s/backup", files);
    lj_rm(p);
}

int main(int argc, char **argv)
{
    if (argc != 7) {
        fprintf(stderr, "usage: %s PORT USER KEY LOCKED_KEY KNOWN_HOSTS FILES\n", argv[0]);
        return 2;
    }
    char target[256];
    snprintf(target, sizeof target, "%s@127.0.0.1:%s", argv[2], argv[1]);
    const char *known = argv[5];
    e200_display_profile profile;
    e200_profile_parse("640x200", &profile);

    /* First visit: trust the host, log in with the key, run commands. */
    e200_term_app ta;
    e200_term_app_init(&ta, &profile, sim_ssh(), target, argv[3], known);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_HOST));
    CHECK(screen_has(&ta, "ssh-ed25519"));
    key(&ta, E200_KEY_CHAR, 'y', 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_OPEN));
    /* Quoting keeps the command's own echo from matching. cat holds the
     * prompt back, which would set a title of its own. */
    type(&ta, "stty size; echo he''llo; printf '\\033]0;live-title\\007\\346\\227\\245\\n'; cat");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(screen_has(&ta, "hello"));
    CHECK(screen_has(&ta, "日"));
    CHECK(strcmp(e200_term_title(ta.term), "live-title") == 0);
    char size[32];
    snprintf(size, sizeof size, "%d %d", e200_term_rows(ta.term), e200_term_cols(ta.term));
    CHECK(screen_has(&ta, size));
    key(&ta, E200_KEY_CHAR, 'c', E200_MOD_CTRL);

    /* A smaller font: the remote side learns the new width. */
    key(&ta, E200_KEY_F3, 0, E200_MOD_CTRL);
    sleep_ms(300);
    type(&ta, "clear; echo W=$(stty size)");
    key(&ta, E200_KEY_ENTER, 0, 0);
    snprintf(size, sizeof size, "W=%d %d", e200_term_rows(ta.term), e200_term_cols(ta.term));
    CHECK(screen_has(&ta, size));

    type(&ta, "exit");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(strcmp(ta.msg, "Closed") == 0);
    e200_term_app_close(&ta);

    /* Second visit with the locked key: no host question, a passphrase one. */
    e200_term_app_init(&ta, &profile, sim_ssh(), target, argv[4], known);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    type(&ta, "wrong");
    key(&ta, E200_KEY_ENTER, 0, 0);
    sleep_ms(200);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    type(&ta, "open sesame");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_OPEN));
    type(&ta, "echo pass''phrase-ok");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(screen_has(&ta, "passphrase-ok"));
    key(&ta, E200_KEY_F8, 0, E200_MOD_CTRL);
    CHECK_EQ(ta.mode, E200_TERM_APP_ENDED);
    e200_term_app_close(&ta);

    /* No key the server takes and no password method: login fails. */
    e200_term_app_init(&ta, &profile, sim_ssh(), target, NULL, known);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(strcmp(ta.msg, "Login failed") == 0);
    e200_term_app_close(&ta);

    test_sftp(target, argv[3], argv[4], known, argv[6], &profile);
    test_filer_live(argv[1], argv[2], argv[3], known, argv[6], &profile);
    test_filer_jobs_live(argv[1], argv[2], argv[3], known, argv[6], &profile);

    sleep_ms(100);
    return check_report("test_ssh_live");
}
