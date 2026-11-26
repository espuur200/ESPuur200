/* The terminal app over the simulator's real SSH (libssh2), against a
 * private sshd that tests/ssh_live.sh starts on the local machine.
 *
 *   test_ssh_live PORT USER KEY LOCKED_KEY KNOWN_HOSTS FILES
 *
 * KEY has no passphrase; LOCKED_KEY has "open sesame". FILES is a folder
 * for SFTP to work in (the server runs as the same user, so its paths are
 * local ones). */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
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

    sleep_ms(100);
    return check_report("test_ssh_live");
}
