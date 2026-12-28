/* The SSH client and the terminal app, run against a stand-in for the
 * target's SSH: a real TCP connection to a local listener, with a fake
 * session that echoes what is typed like a shell on a tty. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "e200/app.h"
#include "e200/host.h"
#include "e200/launcher.h"
#include "e200/term_app.h"
#include "e200/dict.h"
#include "e200/fb.h"
#include "e200/filer_app.h"
#include "e200/kkc.h"
#include "e200/ssh.h"
#include "e200/term_app.h"
#include "e200/utf8.h"

/* ---- The stand-in remote side -------------------------------------------
 *
 * Its SFTP is a folder on the local disk, refusing as OpenSSH does: a
 * plain failure for an existing target or a full directory. */

static struct {
    pthread_mutex_t lock;
    char fp[64];
    char to_client[8192];
    size_t to_n;
    char got[8192]; /* everything the client wrote */
    size_t got_n;
    bool closed;
    int cols, rows, resizes;
    int password_tries;
    int stops, starts, shell_closes;
    bool broken; /* the next shell read says the session broke */
    /* SFTP */
    char root[256];
    bool no_sftp, hold; /* hold: requests wait until it is cleared */
    bool sftp_lost;     /* directory calls answer LOST */
    int sftp_starts, sftp_stops, sftp_opens, sftp_closes;
} R = {.lock = PTHREAD_MUTEX_INITIALIZER};

static void remote_reset(void)
{
    pthread_mutex_lock(&R.lock);
    strcpy(R.fp, "SHA256:fakefingerprint");
    R.to_n = R.got_n = 0;
    R.closed = false;
    R.cols = R.rows = R.resizes = 0;
    R.password_tries = 0;
    R.broken = R.no_sftp = R.hold = R.sftp_lost = false;
    pthread_mutex_unlock(&R.lock);
}

static void remote_send(const char *s)
{
    pthread_mutex_lock(&R.lock);
    size_t n = strlen(s);
    if (R.to_n + n <= sizeof R.to_client) {
        memcpy(R.to_client + R.to_n, s, n);
        R.to_n += n;
    }
    pthread_mutex_unlock(&R.lock);
}

static bool remote_got(const char *s)
{
    pthread_mutex_lock(&R.lock);
    R.got[R.got_n < sizeof R.got ? R.got_n : sizeof R.got - 1] = '\0';
    bool found = strstr(R.got, s) != NULL;
    pthread_mutex_unlock(&R.lock);
    return found;
}

/* Read one of the counters above under the lock. */
static int remote_int(const int *field)
{
    pthread_mutex_lock(&R.lock);
    int v = *field;
    pthread_mutex_unlock(&R.lock);
    return v;
}

static void *f_start(int fd, int timeout_ms)
{
    (void)timeout_ms;
    pthread_mutex_lock(&R.lock);
    R.starts++;
    pthread_mutex_unlock(&R.lock);
    return fd >= 0 ? &R : NULL;
}

static bool f_host_key(void *s, char *type, size_t tc, char *fp, size_t fc)
{
    (void)s;
    snprintf(type, tc, "ssh-ed25519");
    pthread_mutex_lock(&R.lock);
    snprintf(fp, fc, "%s", R.fp);
    pthread_mutex_unlock(&R.lock);
    return true;
}

static bool f_methods(void *s, const char *user, char *out, size_t cap, bool *done, int t)
{
    (void)s;
    (void)user;
    (void)t;
    snprintf(out, cap, "publickey,password");
    *done = false;
    return true;
}

static e200_ssh_auth f_key(void *s, const char *user, const char *key, const char *pp, int t)
{
    (void)s;
    (void)user;
    (void)t;
    if (strcmp(key, "locked") != 0) return E200_SSH_AUTH_DENIED;
    return strcmp(pp, "open sesame") == 0 ? E200_SSH_AUTH_OK : E200_SSH_AUTH_PASSPHRASE;
}

static e200_ssh_auth f_password(void *s, const char *user, const char *pw, int t)
{
    (void)s;
    (void)t;
    pthread_mutex_lock(&R.lock);
    R.password_tries++;
    pthread_mutex_unlock(&R.lock);
    return strcmp(user, "me") == 0 && strcmp(pw, "secret") == 0 ? E200_SSH_AUTH_OK
                                                                : E200_SSH_AUTH_DENIED;
}

static bool f_shell(void *s, const char *term, int cols, int rows, int t)
{
    (void)s;
    (void)t;
    pthread_mutex_lock(&R.lock);
    R.cols = cols;
    R.rows = rows;
    pthread_mutex_unlock(&R.lock);
    remote_send("Welcome\r\n");
    remote_send(strcmp(term, E200_SSH_TERM) == 0 ? "$ " : "bad term ");
    return true;
}

static int f_read(void *s, void *buf, size_t cap, int timeout_ms)
{
    (void)s;
    pthread_mutex_lock(&R.lock);
    size_t n = R.to_n < cap ? R.to_n : cap;
    memcpy(buf, R.to_client, n);
    memmove(R.to_client, R.to_client + n, R.to_n - n);
    R.to_n -= n;
    bool closed = R.closed, broken = R.broken;
    pthread_mutex_unlock(&R.lock);
    if (broken) return -2;
    if (n > 0) return (int)n;
    if (closed) return -1;
    struct timespec ts = {0, (long)timeout_ms * 1000000L};
    nanosleep(&ts, NULL);
    return 0;
}

static bool f_write(void *s, const void *buf, size_t n, int t)
{
    (void)s;
    (void)t;
    pthread_mutex_lock(&R.lock);
    if (R.got_n + n < sizeof R.got) {
        memcpy(R.got + R.got_n, buf, n);
        R.got_n += n;
    }
    R.got[R.got_n] = '\0';
    bool bye = strstr(R.got, "exit\r") != NULL;
    if (bye) R.closed = true;
    pthread_mutex_unlock(&R.lock);
    /* Echo, as a tty does. */
    char echo[256];
    size_t m = n < sizeof echo - 1 ? n : sizeof echo - 1;
    memcpy(echo, buf, m);
    echo[m] = '\0';
    if (!bye) remote_send(echo);
    return true;
}

static bool f_resize(void *s, int cols, int rows, int t)
{
    (void)s;
    (void)t;
    pthread_mutex_lock(&R.lock);
    R.cols = cols;
    R.rows = rows;
    R.resizes++;
    pthread_mutex_unlock(&R.lock);
    return true;
}

static void f_stop(void *s)
{
    (void)s;
    pthread_mutex_lock(&R.lock);
    R.stops++;
    pthread_mutex_unlock(&R.lock);
}

static void f_close_shell(void *s, int t)
{
    (void)s;
    (void)t;
    pthread_mutex_lock(&R.lock);
    R.shell_closes++;
    pthread_mutex_unlock(&R.lock);
}

static void bump(int *field)
{
    pthread_mutex_lock(&R.lock);
    (*field)++;
    pthread_mutex_unlock(&R.lock);
}

/* Wait while the test holds requests back. */
static void held(void)
{
    for (;;) {
        pthread_mutex_lock(&R.lock);
        bool h = R.hold;
        pthread_mutex_unlock(&R.lock);
        if (!h) return;
        struct timespec ts = {0, 2000000L};
        nanosleep(&ts, NULL);
    }
}

static void local_path(const char *path, char *out, size_t cap)
{
    pthread_mutex_lock(&R.lock);
    snprintf(out, cap, "%s%s%s", R.root, path[0] == '/' ? "" : "/", path);
    pthread_mutex_unlock(&R.lock);
}

static e200_fs_err from_errno(int e)
{
    switch (e) {
    case ENOENT:
    case ENOTDIR: return E200_FS_MISSING;
    case EACCES:
    case EPERM: return E200_FS_DENIED;
    default: return E200_FS_IO; /* as OpenSSH answers */
    }
}

typedef struct {
    DIR *dir;
    FILE *file;
    char path[512];
} f_handle;

/* Open handles, closed when SFTP stops, as the real ops do. */
static f_handle *f_open_list[64];

static void f_track(f_handle *h, bool on)
{
    pthread_mutex_lock(&R.lock);
    for (int i = 0; i < 64; i++)
        if (on ? !f_open_list[i] : f_open_list[i] == h) {
            f_open_list[i] = on ? h : NULL;
            break;
        }
    pthread_mutex_unlock(&R.lock);
}

static bool f_sftp_start(void *s, int t)
{
    (void)s;
    (void)t;
    bump(&R.sftp_starts);
    pthread_mutex_lock(&R.lock);
    bool no = R.no_sftp;
    pthread_mutex_unlock(&R.lock);
    return !no;
}

static void f_sftp_stop(void *s, int t)
{
    (void)s;
    (void)t;
    bump(&R.sftp_stops);
    pthread_mutex_lock(&R.lock);
    for (int i = 0; i < 64; i++) {
        f_handle *h = f_open_list[i];
        if (!h) continue;
        if (h->dir) closedir(h->dir);
        if (h->file) fclose(h->file);
        free(h);
        f_open_list[i] = NULL;
    }
    pthread_mutex_unlock(&R.lock);
}

static void fill_info(const struct stat *st, e200_fs_info *out)
{
    out->kind = S_ISDIR(st->st_mode)   ? E200_FS_DIR
                : S_ISREG(st->st_mode) ? E200_FS_FILE
                : S_ISLNK(st->st_mode) ? E200_FS_LINK
                                       : E200_FS_OTHER;
    out->size = (uint64_t)st->st_size;
    out->mtime = (int64_t)st->st_mtime;
}

static e200_fs_err f_sftp_stat(void *s, const char *path, bool follow, e200_fs_info *out, int t)
{
    (void)s;
    (void)t;
    held();
    if (strcmp(path, "/lost") == 0) return E200_FS_LOST;
    char p[512];
    local_path(path, p, sizeof p);
    struct stat st;
    if ((follow ? stat(p, &st) : lstat(p, &st)) != 0) return from_errno(errno);
    fill_info(&st, out);
    return E200_FS_OK;
}

static e200_fs_err f_sftp_realpath(void *s, const char *path, char *out, size_t cap, int t)
{
    (void)s;
    (void)t;
    held();
    snprintf(out, cap, "%s", strcmp(path, ".") == 0 ? "/home/me" : path);
    return E200_FS_OK;
}

static bool lost_now(void)
{
    pthread_mutex_lock(&R.lock);
    bool l = R.sftp_lost;
    pthread_mutex_unlock(&R.lock);
    return l;
}

static void *f_sftp_opendir(void *s, const char *path, e200_fs_err *err, int t)
{
    (void)s;
    (void)t;
    held();
    if (lost_now()) {
        *err = E200_FS_LOST;
        return NULL;
    }
    f_handle *h = calloc(1, sizeof *h);
    local_path(path, h->path, sizeof h->path);
    h->dir = opendir(h->path);
    if (!h->dir) {
        *err = from_errno(errno);
        free(h);
        return NULL;
    }
    bump(&R.sftp_opens);
    f_track(h, true);
    *err = E200_FS_OK;
    return h;
}

static e200_fs_err f_sftp_readdir(void *s, void *dir, char *name, size_t cap, e200_fs_info *info,
                                  bool *end, int t)
{
    (void)s;
    (void)t;
    held();
    f_handle *h = dir;
    struct dirent *d = readdir(h->dir);
    *end = d == NULL;
    if (!d) return E200_FS_OK;
    snprintf(name, cap, "%s", d->d_name);
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", h->path, d->d_name);
    struct stat st;
    if (lstat(p, &st) == 0) fill_info(&st, info);
    return E200_FS_OK;
}

static void *f_sftp_open(void *s, const char *path, bool write, e200_fs_err *err, int t)
{
    (void)s;
    (void)t;
    held();
    f_handle *h = calloc(1, sizeof *h);
    local_path(path, h->path, sizeof h->path);
    h->file = fopen(h->path, write ? "wb" : "rb");
    if (!h->file) {
        *err = from_errno(errno);
        free(h);
        return NULL;
    }
    bump(&R.sftp_opens);
    f_track(h, true);
    *err = E200_FS_OK;
    return h;
}

static e200_fs_err f_sftp_read(void *s, void *file, void *buf, size_t cap, size_t *got, int t)
{
    (void)s;
    (void)t;
    held();
    if (lost_now()) return E200_FS_LOST;
    f_handle *h = file;
    *got = fread(buf, 1, cap, h->file);
    return ferror(h->file) ? E200_FS_IO : E200_FS_OK;
}

static e200_fs_err f_sftp_write(void *s, void *file, const void *buf, size_t n, int t)
{
    (void)s;
    (void)t;
    held();
    if (lost_now()) return E200_FS_LOST;
    f_handle *h = file;
    return fwrite(buf, 1, n, h->file) == n ? E200_FS_OK : E200_FS_IO;
}

static e200_fs_err f_sftp_close(void *s, void *handle, int t)
{
    (void)s;
    (void)t;
    f_handle *h = handle;
    f_track(h, false);
    if (h->dir) closedir(h->dir);
    if (h->file) fclose(h->file);
    free(h);
    bump(&R.sftp_closes);
    return E200_FS_OK;
}

static e200_fs_err f_sftp_set_mtime(void *s, const char *path, int64_t mtime, int t)
{
    (void)s;
    (void)t;
    held();
    char p[512];
    local_path(path, p, sizeof p);
    struct timespec times[2] = {{(time_t)mtime, 0}, {(time_t)mtime, 0}};
    return utimensat(AT_FDCWD, p, times, 0) == 0 ? E200_FS_OK : from_errno(errno);
}

static e200_fs_err f_sftp_rename(void *s, const char *from, const char *to, bool overwrite, int t)
{
    (void)s;
    (void)t;
    held();
    char a[512], b[512];
    local_path(from, a, sizeof a);
    local_path(to, b, sizeof b);
    struct stat st;
    if (!overwrite && lstat(b, &st) == 0) return E200_FS_IO;
    return rename(a, b) == 0 ? E200_FS_OK : from_errno(errno);
}

static e200_fs_err f_sftp_remove(void *s, const char *path, int t)
{
    (void)s;
    (void)t;
    held();
    char p[512];
    local_path(path, p, sizeof p);
    return unlink(p) == 0 ? E200_FS_OK : from_errno(errno);
}

static e200_fs_err f_sftp_mkdir(void *s, const char *path, int t)
{
    (void)s;
    (void)t;
    held();
    char p[512];
    local_path(path, p, sizeof p);
    return mkdir(p, 0755) == 0 ? E200_FS_OK : from_errno(errno);
}

static e200_fs_err f_sftp_rmdir(void *s, const char *path, int t)
{
    (void)s;
    (void)t;
    held();
    char p[512];
    local_path(path, p, sizeof p);
    return rmdir(p) == 0 ? E200_FS_OK : from_errno(errno);
}

static const e200_ssh_ops fake = {
    .start = f_start,
    .host_key = f_host_key,
    .auth_methods = f_methods,
    .auth_key = f_key,
    .auth_password = f_password,
    .open_shell = f_shell,
    .read = f_read,
    .write = f_write,
    .resize = f_resize,
    .close_shell = f_close_shell,
    .stop = f_stop,
    .sftp_start = f_sftp_start,
    .sftp_stop = f_sftp_stop,
    .sftp_stat = f_sftp_stat,
    .sftp_realpath = f_sftp_realpath,
    .sftp_opendir = f_sftp_opendir,
    .sftp_readdir = f_sftp_readdir,
    .sftp_open = f_sftp_open,
    .sftp_read = f_sftp_read,
    .sftp_write = f_sftp_write,
    .sftp_close = f_sftp_close,
    .sftp_set_mtime = f_sftp_set_mtime,
    .sftp_rename = f_sftp_rename,
    .sftp_remove = f_sftp_remove,
    .sftp_mkdir = f_sftp_mkdir,
    .sftp_rmdir = f_sftp_rmdir,
};

/* Accept connections as they come, so that the backlog never fills; the
 * stand-in session does not use the socket. */
static void *acceptor(void *arg)
{
    int fd = *(int *)arg;
    for (;;) {
        int c = accept(fd, NULL, NULL);
        if (c < 0) return NULL;
        close(c);
    }
}

/* A listener that accepts connections and holds them open. */
static int listen_port(int *fd_out)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof a;
    if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 16) != 0 ||
        getsockname(fd, (struct sockaddr *)&a, &len) != 0)
        return -1;
    *fd_out = fd;
    return ntohs(a.sin_port);
}

/* ---- Helpers ------------------------------------------------------------- */

static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

/* Tick until the app is in `mode`, up to two seconds. */
static bool wait_mode(e200_term_app *ta, e200_term_app_mode mode)
{
    for (int i = 0; i < 400; i++) {
        e200_term_app_tick(ta);
        if (ta->mode == mode) return true;
        sleep_ms(5);
    }
    return false;
}

/* Tick until the terminal shows `text` somewhere, up to two seconds. */
static bool screen_has(e200_term_app *ta, const char *text)
{
    for (int i = 0; i < 400; i++) {
        e200_term_app_tick(ta);
        char all[8192];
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
        sleep_ms(5);
    }
    return false;
}

static bool wait_got(const char *s)
{
    for (int i = 0; i < 400; i++) {
        if (remote_got(s)) return true;
        sleep_ms(5);
    }
    return false;
}

static e200_term_app_result key(e200_term_app *ta, e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    return e200_term_app_handle_key(ta, &ev);
}

static void type(e200_term_app *ta, const char *s)
{
    const char *p = s, *end = s + strlen(s);
    while (p < end) key(ta, E200_KEY_CHAR, e200_utf8_next(&p, end), 0);
}

static const e200_display_profile *profile(void)
{
    static e200_display_profile p;
    e200_profile_parse("640x200", &p);
    return &p;
}

static char target[64];
static char known[256];

/* ---- Tests --------------------------------------------------------------- */

static void test_targets(void)
{
    e200_ssh_target t;
    CHECK(e200_ssh_parse_target("me@host", &t));
    CHECK(strcmp(t.user, "me") == 0 && strcmp(t.host, "host") == 0 && strcmp(t.port, "22") == 0);
    CHECK(e200_ssh_parse_target("a.b@c@example.org:2222", &t));
    CHECK(strcmp(t.user, "a.b@c") == 0 && strcmp(t.host, "example.org") == 0);
    CHECK(strcmp(t.port, "2222") == 0);
    CHECK(e200_ssh_parse_target("me@[::1]:23", &t));
    CHECK(strcmp(t.host, "::1") == 0 && strcmp(t.port, "23") == 0);
    char text[128];
    e200_ssh_target_text(&t, text, sizeof text);
    CHECK(strcmp(text, "me@[::1]:23") == 0);
    CHECK(e200_ssh_parse_target("me@host:22", &t));
    e200_ssh_target_text(&t, text, sizeof text);
    CHECK(strcmp(text, "me@host") == 0);

    CHECK(!e200_ssh_parse_target("host", &t));
    CHECK(!e200_ssh_parse_target("@host", &t));
    CHECK(!e200_ssh_parse_target("me@", &t));
    CHECK(!e200_ssh_parse_target("me@host:", &t));
    CHECK(!e200_ssh_parse_target("me@host:0", &t));
    CHECK(!e200_ssh_parse_target("me@host:70000", &t));
    CHECK(!e200_ssh_parse_target("me@host:2x", &t));
    CHECK(!e200_ssh_parse_target("me@::1", &t));
    CHECK(!e200_ssh_parse_target("me@ho st", &t));
    CHECK(!e200_ssh_parse_target("me@host\n", &t));
}

static void test_known_hosts(void)
{
    const char *path = "test_ssh_known_hosts";
    remove(path);
    CHECK_EQ(e200_known_hosts_check(path, "h:22", "ssh-ed25519", "SHA256:a"), E200_HOST_UNKNOWN);
    CHECK_EQ(e200_known_hosts_check(NULL, "h:22", "ssh-ed25519", "SHA256:a"), E200_HOST_UNKNOWN);
    CHECK(e200_known_hosts_add(path, "h:22", "ssh-ed25519", "SHA256:a"));
    CHECK(e200_known_hosts_add(path, "h:2222", "ssh-ed25519", "SHA256:b"));
    CHECK_EQ(e200_known_hosts_check(path, "h:22", "ssh-ed25519", "SHA256:a"), E200_HOST_KNOWN);
    CHECK_EQ(e200_known_hosts_check(path, "h:22", "ssh-ed25519", "SHA256:b"), E200_HOST_CHANGED);
    CHECK_EQ(e200_known_hosts_check(path, "h:2222", "ssh-ed25519", "SHA256:b"), E200_HOST_KNOWN);
    /* Another key type for the same host is a new question, not a change. */
    CHECK_EQ(e200_known_hosts_check(path, "h:22", "ssh-rsa", "SHA256:c"), E200_HOST_UNKNOWN);
    CHECK_EQ(e200_known_hosts_check(path, "g:22", "ssh-ed25519", "SHA256:a"), E200_HOST_UNKNOWN);
    remove(path);
}

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static void test_aliases(void)
{
    const char *path = "test_ssh_aliases";
    write_text(path,
               "# defaults first\n"
               "IdentityFile ~/keys/default\n"
               "\n"
               "Host work w\n"
               "    HostName work.example.org\n"
               "    user   alice\n"
               "    Port=2222\n"
               "    IdentityFile \"/keys/work key\"\n"
               "    Port 9999\n"
               "Host *.example.org\n"
               "    User nobody\n"
               "Host jump\n"
               "    ProxyJump bastion\n"
               "Host plain\n"
               "Match host foo\n"
               "    User matched\n"
               "Host *\n"
               "    User bob\n");
    e200_ssh_aliases a;
    CHECK(e200_ssh_aliases_load(&a, path));
    CHECK_EQ(a.count, 4); /* work, w, jump, plain: patterns are skipped */
    CHECK(strcmp(a.items[0].alias, "work") == 0 && strcmp(a.items[1].alias, "w") == 0);
    CHECK(strcmp(a.items[1].host, "work.example.org") == 0);
    CHECK(strcmp(a.items[0].port, "2222") == 0); /* the first value wins */
    CHECK(strcmp(a.items[0].key_file, "/keys/work key") == 0);
    CHECK(a.items[2].proxy);
    CHECK(a.items[3].user[0] == '\0'); /* Match blocks are skipped */
    CHECK(strcmp(a.any.user, "bob") == 0);
    const char *home = getenv("HOME");
    char want[512];
    snprintf(want, sizeof want, "%s/keys/default", home ? home : "~");
    if (home && *home) CHECK(strcmp(a.any.key_file, want) == 0);

    e200_ssh_target t;
    char key[256];
    CHECK_EQ(e200_ssh_resolve(&a, "work", "/k/settings", &t, key, sizeof key), E200_SSH_RESOLVED);
    CHECK(strcmp(t.user, "alice") == 0 && strcmp(t.host, "work.example.org") == 0);
    CHECK(strcmp(t.port, "2222") == 0 && strcmp(key, "/keys/work key") == 0);
    /* What is typed wins. */
    CHECK_EQ(e200_ssh_resolve(&a, "carol@w:22", NULL, &t, key, sizeof key), E200_SSH_RESOLVED);
    CHECK(strcmp(t.user, "carol") == 0 && strcmp(t.port, "22") == 0);
    CHECK(strcmp(t.host, "work.example.org") == 0);
    /* Not an alias: a host, with the settings for every host. */
    CHECK_EQ(e200_ssh_resolve(&a, "other.org", NULL, &t, key, sizeof key), E200_SSH_RESOLVED);
    CHECK(strcmp(t.user, "bob") == 0 && strcmp(t.host, "other.org") == 0);
    if (home && *home) CHECK(strcmp(key, want) == 0);
    CHECK_EQ(e200_ssh_resolve(&a, "jump", NULL, &t, key, sizeof key), E200_SSH_PROXY);
    CHECK_EQ(e200_ssh_resolve(&a, "bad host", NULL, &t, key, sizeof key), E200_SSH_BAD_TEXT);

    /* Without the file: a user must be typed, and the settings' key is used. */
    CHECK(e200_ssh_aliases_load(&a, "no-such-file"));
    CHECK_EQ(a.count, 0);
    CHECK_EQ(e200_ssh_resolve(&a, "host", "/k", &t, key, sizeof key), E200_SSH_NEED_USER);
    CHECK_EQ(e200_ssh_resolve(&a, "me@host", "/k", &t, key, sizeof key), E200_SSH_RESOLVED);
    CHECK(strcmp(key, "/k") == 0);
    CHECK_EQ(e200_ssh_resolve(NULL, "me@host", NULL, &t, key, sizeof key), E200_SSH_RESOLVED);
    CHECK(key[0] == '\0');
    remove(path);
}

/* An alias picked from the list reaches the right host and port. */
static void test_alias_session(int port)
{
    remote_reset();
    remove(known);
    const char *path = "test_ssh_aliases_app";
    char text[256];
    snprintf(text, sizeof text,
             "Host box\n  HostName 127.0.0.1\n  User me\n  Port %d\n"
             "Host far\n  HostName far.example.org\n  ProxyCommand nc %%h %%p\n",
             port);
    write_text(path, text);
    e200_term_app ta;
    e200_term_app_init(&ta, profile(), &fake, NULL, NULL, known);
    e200_term_app_set_aliases(&ta, path);
    CHECK_EQ(ta.aliases.count, 2);
    key(&ta, E200_KEY_DOWN, 0, 0);
    key(&ta, E200_KEY_DOWN, 0, 0);
    CHECK(strcmp(ta.input, "far") == 0);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(ta.mode, E200_TERM_APP_SETUP);
    CHECK(strcmp(ta.msg, "Needs a proxy") == 0);
    key(&ta, E200_KEY_UP, 0, 0);
    CHECK(strcmp(ta.input, "box") == 0);
    key(&ta, E200_KEY_ENTER, 0, 0);
    char want[64];
    snprintf(want, sizeof want, "box (me@127.0.0.1:%d)", port);
    CHECK(screen_has(&ta, want));
    CHECK(wait_mode(&ta, E200_TERM_APP_HOST));
    key(&ta, E200_KEY_CHAR, 'y', 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    key(&ta, E200_KEY_ESC, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    /* Back on the connect screen, the alias is offered again. */
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(ta.input, "box") == 0);
    e200_term_app_close(&ta);
    remove(path);
    remove(known);
}

static void test_session(e200_kkc *kkc)
{
    remote_reset();
    remove(known);
    e200_term_app ta;
    e200_term_app_init(&ta, profile(), &fake, target, NULL, known);
    e200_term_app_set_japanese(&ta, kkc);
    CHECK_EQ(ta.mode, E200_TERM_APP_SETUP);
    CHECK(ta.term != NULL);

    /* A bad target is refused on the spot. */
    char saved[sizeof ta.input];
    strcpy(saved, ta.input);
    key(&ta, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
    type(&ta, "nouser");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(ta.mode, E200_TERM_APP_SETUP);
    CHECK(strcmp(ta.msg, "Need user@host") == 0);
    key(&ta, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
    type(&ta, saved);

    /* New host: asked about in the terminal. */
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(ta.mode, E200_TERM_APP_CONNECTING);
    CHECK(wait_mode(&ta, E200_TERM_APP_HOST));
    CHECK(screen_has(&ta, "SHA256:fakefingerprint"));
    key(&ta, E200_KEY_CHAR, 'x', 0); /* not an answer */
    CHECK_EQ(ta.mode, E200_TERM_APP_HOST);
    key(&ta, E200_KEY_CHAR, 'y', 0);

    /* Password: a wrong one is asked for again. Nothing typed is shown. */
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    CHECK(screen_has(&ta, "me@127.0.0.1's password:"));
    type(&ta, "wrong");
    CHECK(!screen_has(&ta, "wrong"));
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_CONNECTING) || ta.mode == E200_TERM_APP_SECRET);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    type(&ta, "secrex");
    key(&ta, E200_KEY_BACKSPACE, 0, 0);
    type(&ta, "t");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(ta.input_len, 0);

    /* The shell. */
    CHECK(wait_mode(&ta, E200_TERM_APP_OPEN));
    CHECK(screen_has(&ta, "Welcome"));
    CHECK_EQ(remote_int(&R.password_tries), 2);
    CHECK_EQ(remote_int(&R.cols), e200_term_cols(ta.term));
    CHECK_EQ(remote_int(&R.rows), e200_term_rows(ta.term));
    type(&ta, "ls -l");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_got("ls -l\r"));
    CHECK(screen_has(&ta, "$ ls -l"));

    /* Function keys go to the remote side; Ctrl and one does the device's. */
    key(&ta, E200_KEY_F1, 0, 0);
    key(&ta, E200_KEY_F10, 0, 0);
    key(&ta, E200_KEY_F9, 0, 0);
    key(&ta, E200_KEY_F9, 0, E200_MOD_SHIFT);
    CHECK(wait_got("\033OP\033[21~\033[20~\033[20;2~"));
    /* Ctrl+\ is the remote program's too; Ctrl+@ sends a NUL. */
    key(&ta, E200_KEY_CHAR, '\\', E200_MOD_CTRL);
    CHECK(wait_got("\034"));
    CHECK(!ta.ime.on);
    key(&ta, E200_KEY_CHAR, 'c', E200_MOD_CTRL);
    CHECK(wait_got("\003"));
    CHECK_EQ(key(&ta, E200_KEY_F10, 0, E200_MOD_CTRL), E200_TERM_APP_LEAVE);
    CHECK_EQ(ta.mode, E200_TERM_APP_OPEN);

    /* Ctrl+F1 lists the device's keys over the session; while it shows,
     * no key reaches the remote program, and Ctrl+F1 or Esc closes it. */
    key(&ta, E200_KEY_F1, 0, E200_MOD_CTRL);
    CHECK(ta.help);
    key(&ta, E200_KEY_CHAR, 'Z', 0);
    key(&ta, E200_KEY_DOWN, 0, 0);
    CHECK_EQ(ta.pages.top, 1); /* Down scrolls help, not the remote program */
    key(&ta, E200_KEY_F1, 0, E200_MOD_CTRL);
    CHECK(!ta.help);
    key(&ta, E200_KEY_F1, 0, E200_MOD_CTRL);
    key(&ta, E200_KEY_ESC, 0, 0);
    CHECK(!ta.help);
    CHECK_EQ(ta.mode, E200_TERM_APP_OPEN);
    key(&ta, E200_KEY_CHAR, 'W', 0);
    CHECK(wait_got("W"));
    CHECK(!remote_got("Z"));

    /* The menu over the session: Alt alone opens it, and while it shows
     * nothing reaches the remote side; Alt with a key still does. */
    key(&ta, E200_KEY_MENU, 0, 0);
    CHECK(ta.menu.open);
    key(&ta, E200_KEY_CHAR, 'k', 0);
    key(&ta, E200_KEY_ESC, 0, 0);
    key(&ta, E200_KEY_ESC, 0, 0);
    CHECK(!ta.menu.open);
    key(&ta, E200_KEY_CHAR, 'b', E200_MOD_ALT);
    CHECK(wait_got("\033b"));
    CHECK(!remote_got("k"));
    int font = ta.font_px;
    key(&ta, E200_KEY_MENU, 0, 0);
    key(&ta, E200_KEY_CHAR, 'v', 0);
    key(&ta, E200_KEY_CHAR, 's', 0); /* View, Font Size */
    CHECK(ta.font_px != font);
    key(&ta, E200_KEY_MENU, 0, 0);
    key(&ta, E200_KEY_CHAR, 'v', 0);
    key(&ta, E200_KEY_CHAR, 's', 0);
    while (ta.font_px != font) key(&ta, E200_KEY_F3, 0, E200_MOD_CTRL);
    CHECK_EQ(ta.mode, E200_TERM_APP_OPEN);

    /* A smaller font makes a bigger terminal, and the remote side is told. */
    int cols = e200_term_cols(ta.term);
    key(&ta, E200_KEY_F3, 0, E200_MOD_CTRL);
    CHECK(e200_term_cols(ta.term) > cols);
    for (int i = 0; i < 100 && remote_int(&R.cols) != e200_term_cols(ta.term); i++) sleep_ms(5);
    CHECK_EQ(remote_int(&R.cols), e200_term_cols(ta.term));

    /* Japanese input: settled text goes out as typed. */
    key(&ta, E200_KEY_CHAR, ' ', E200_MOD_CTRL);
    CHECK(ta.ime.on);
    type(&ta, "aiu");
    CHECK(!remote_got("aiu"));
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_got("\xE3\x81\x82\xE3\x81\x84\xE3\x81\x86")); /* あいう */
    /* With nothing composed, Enter and Ctrl chords still reach the shell. */
    key(&ta, E200_KEY_ENTER, 0, 0);
    key(&ta, E200_KEY_CHAR, 'd', E200_MOD_CTRL);
    CHECK(wait_got("\r\004"));
    key(&ta, E200_KEY_KANA, 0, 0);
    CHECK(!ta.ime.on);

    /* Scroll back over lines that went off the top. */
    for (int i = 0; i < 40; i++) remote_send("line\r\n");
    CHECK(screen_has(&ta, "line"));
    key(&ta, E200_KEY_PAGE_UP, 0, E200_MOD_SHIFT);
    CHECK(e200_term_view_offset(ta.term) > 0);
    type(&ta, "q");
    CHECK_EQ(e200_term_view_offset(ta.term), 0);

    /* The shell ends. */
    type(&ta, "exit");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(screen_has(&ta, "Connection closed."));
    CHECK(ta.ssh == NULL);

    /* Again: the host is known now, so the next question is the password. */
    remote_reset();
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(ta.mode, E200_TERM_APP_SETUP);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    key(&ta, E200_KEY_ESC, 0, 0); /* gives up logging in */
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(strcmp(ta.msg, "Login failed") == 0);

    /* A changed host key is refused without a question. */
    remote_reset();
    pthread_mutex_lock(&R.lock);
    strcpy(R.fp, "SHA256:someoneelse");
    pthread_mutex_unlock(&R.lock);
    key(&ta, E200_KEY_ENTER, 0, 0);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(strcmp(ta.msg, "HOST KEY BAD") == 0);
    CHECK(screen_has(&ta, "HOST KEY HAS CHANGED"));
    CHECK_EQ(e200_known_hosts_check(known, "127.0.0.1:" , "ssh-ed25519", "x"), E200_HOST_UNKNOWN);

    /* Ending a session by hand. */
    remote_reset();
    key(&ta, E200_KEY_ENTER, 0, 0);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    type(&ta, "secret");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_OPEN));
    key(&ta, E200_KEY_F8, 0, E200_MOD_CTRL);
    CHECK_EQ(ta.mode, E200_TERM_APP_ENDED);
    CHECK(strcmp(ta.msg, "Disconnected") == 0);
    CHECK_EQ(key(&ta, E200_KEY_F9, 0, 0), E200_TERM_APP_LEAVE);

    e200_term_app_close(&ta);
    remove(known);
}

static void test_refuse_and_passphrase(void)
{
    remote_reset();
    remove(known);
    e200_term_app ta;
    e200_term_app_init(&ta, profile(), &fake, target, "locked", known);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_HOST));
    key(&ta, E200_KEY_CHAR, 'n', 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(strcmp(ta.msg, "Not trusted") == 0);
    CHECK_EQ(e200_known_hosts_check(known, "127.0.0.1:1", "ssh-ed25519", "x"), E200_HOST_UNKNOWN);

    /* A locked key asks for its passphrase before any password. */
    key(&ta, E200_KEY_ENTER, 0, 0);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_HOST));
    key(&ta, E200_KEY_CHAR, 'y', 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_SECRET));
    CHECK(screen_has(&ta, "Passphrase for the key file:"));
    type(&ta, "open sesame");
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_OPEN));
    CHECK_EQ(remote_int(&R.password_tries), 0);
    e200_term_app_close(&ta);
    remove(known);
}

static void test_no_ssh_and_no_server(int dead_port)
{
    e200_term_app ta;
    e200_term_app_init(&ta, profile(), NULL, "me@127.0.0.1", NULL, NULL);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(strcmp(ta.msg, "No SSH") == 0);
    e200_term_app_close(&ta);

    /* Tried out away from a device: only the way out does anything. */
    e200_tryout = true;
    e200_term_app_init(&ta, profile(), NULL, "", NULL, NULL);
    type(&ta, "me@127.0.0.1");
    key(&ta, E200_KEY_ENTER, 0, 0);
    key(&ta, E200_KEY_F10, 0, 0);
    CHECK_EQ(ta.mode, E200_TERM_APP_SETUP);
    CHECK_EQ(ta.input_len, 0);
    CHECK(ta.ssh == NULL);
    const e200_key_event esc = {E200_KEY_ESC, 0, 0};
    CHECK_EQ(e200_term_app_handle_key(&ta, &esc), E200_TERM_APP_LEAVE);
    e200_term_app_close(&ta);
    e200_tryout = false;

    char t[64];
    snprintf(t, sizeof t, "me@127.0.0.1:%d", dead_port);
    e200_term_app_init(&ta, profile(), &fake, t, NULL, NULL);
    key(&ta, E200_KEY_ENTER, 0, 0);
    CHECK(wait_mode(&ta, E200_TERM_APP_ENDED));
    CHECK(strcmp(ta.msg, "No connection") == 0);
    e200_term_app_close(&ta);
}

/* On the host, Ctrl+F10 goes from the editor to the terminal and back,
 * and the session goes on while the editor shows. */
static void test_editor_switch(void)
{
    remote_reset();
    remove(known);
    e200_app app;
    CHECK(e200_app_open(&app, profile(), ".", "./test_ssh_note.md"));
    e200_host host;
    e200_host_init(&host);
    CHECK_EQ(e200_host_add(&host, &e200_editor_host_app, &app), 0);
    e200_key_event f10 = {E200_KEY_F10, 0, E200_MOD_CTRL};
    /* With the editor alone, Ctrl+F10 does nothing: it does not save. */
    e200_key_event x = {E200_KEY_CHAR, 'x', 0};
    e200_host_handle_key(&host, &x);
    CHECK(e200_host_handle_key(&host, &f10));
    CHECK_EQ(host.front, 0);
    CHECK(app.ed.modified);

    e200_term_app ta;
    e200_term_app_init(&ta, profile(), &fake, target, NULL, known);
    CHECK_EQ(e200_host_add(&host, &e200_term_host_app, &ta), 1);
    e200_host_handle_key(&host, &f10);
    CHECK_EQ(host.front, 1);
    e200_key_event enter = {E200_KEY_ENTER, 0, 0};
    e200_host_handle_key(&host, &enter);
    CHECK(e200_host_wants_tick(&host));
    for (int i = 0; i < 400 && ta.mode != E200_TERM_APP_HOST; i++) {
        e200_host_tick(&host, 0, true);
        sleep_ms(5);
    }
    CHECK_EQ(ta.mode, E200_TERM_APP_HOST);
    e200_host_handle_key(&host, &f10);
    CHECK_EQ(host.front, 0);
    /* Typing goes to the note again, and the session waits behind it. */
    size_t len = e200_buf_len(&app.ed.buf);
    e200_host_handle_key(&host, &x);
    CHECK_EQ(e200_buf_len(&app.ed.buf), len + 1);
    e200_host_tick(&host, 0, true);
    e200_host_handle_key(&host, &f10);
    CHECK_EQ(host.front, 1);
    CHECK_EQ(ta.mode, E200_TERM_APP_HOST);

    /* Closing the window goes through the editor's question about saving. */
    e200_key_event quit = {E200_KEY_QUIT, 0, 0};
    CHECK(e200_host_handle_key(&host, &quit));
    CHECK_EQ(host.front, 0);
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    /* N throws the changes away; then the terminal asks about its
     * session, and Y ends it and the program. */
    e200_key_event n = {E200_KEY_CHAR, 'n', 0};
    CHECK(e200_host_handle_key(&host, &n));
    CHECK_EQ(host.front, 1);
    CHECK(ta.ask_end);
    e200_key_event y = {E200_KEY_CHAR, 'y', 0};
    CHECK(!e200_host_handle_key(&host, &y));
    CHECK(ta.ssh == NULL);

    /* Esc on the terminal's connect screen goes back to the editor. */
    e200_term_app_close(&ta);
    e200_term_app_init(&ta, profile(), &fake, target, NULL, known);
    e200_app_close(&app);
    CHECK(e200_app_open(&app, profile(), ".", "./test_ssh_note.md"));
    e200_host_show(&host, 1);
    e200_key_event esc = {E200_KEY_ESC, 0, 0};
    e200_host_handle_key(&host, &esc);
    CHECK_EQ(host.front, 0);

    e200_app_close(&app);
    e200_term_app_close(&ta);
    remove(known);
}

/* Start a session on the host's terminal (app 1) and wait for the host
 * key question, so that the session is there. */
static void host_session(e200_host *host, e200_term_app *ta)
{
    e200_host_show(host, 1);
    e200_key_event enter = {E200_KEY_ENTER, 0, 0};
    e200_host_handle_key(host, &enter);
    for (int i = 0; i < 400 && ta->mode != E200_TERM_APP_HOST; i++) {
        e200_host_tick(host, 0, true);
        sleep_ms(5);
    }
    CHECK_EQ(ta->mode, E200_TERM_APP_HOST);
}

static bool host_key(e200_host *host, e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    return e200_host_handle_key(host, &ev);
}

/* Closing asks every app in turn; an answer of no keeps the program. */
static void test_host_closing(void)
{
    remote_reset();
    remove(known);
    e200_app app;
    e200_term_app ta;
    e200_host host;

    /* Nothing to lose: closing ends the program at once. */
    CHECK(e200_app_open(&app, profile(), ".", "./test_ssh_note.md"));
    e200_term_app_init(&ta, profile(), &fake, target, NULL, known);
    e200_host_init(&host);
    e200_host_add(&host, &e200_editor_host_app, &app);
    e200_host_add(&host, &e200_term_host_app, &ta);
    CHECK(!host_key(&host, E200_KEY_QUIT, 0, 0));
    e200_app_close(&app);
    e200_term_app_close(&ta);

    /* The editor's Ctrl+Q with nothing unsaved: the terminal's session is
     * asked about, and Cancel keeps the program with the terminal shown. */
    CHECK(e200_app_open(&app, profile(), ".", "./test_ssh_note.md"));
    e200_term_app_init(&ta, profile(), &fake, target, NULL, known);
    e200_host_init(&host);
    e200_host_add(&host, &e200_editor_host_app, &app);
    e200_host_add(&host, &e200_term_host_app, &ta);
    host_session(&host, &ta);
    e200_host_show(&host, 0);
    CHECK(host_key(&host, E200_KEY_CHAR, 'q', E200_MOD_CTRL));
    CHECK_EQ(host.front, 1);
    CHECK(ta.ask_end);
    CHECK(strcmp(ta.msg, "End session?") == 0);
    /* While it asks, Ctrl+F10 does not leave, and other keys keep asking. */
    CHECK(host_key(&host, E200_KEY_F10, 0, E200_MOD_CTRL));
    CHECK_EQ(host.front, 1);
    CHECK(host_key(&host, E200_KEY_CHAR, 'x', 0));
    CHECK(ta.ask_end);
    CHECK(host_key(&host, E200_KEY_F9, 0, 0));
    CHECK(!ta.ask_end && !host.closing);
    CHECK_EQ(ta.mode, E200_TERM_APP_HOST); /* the session goes on */

    /* Unsaved text: the editor asks first; Esc there stops the closing
     * before the terminal is asked. */
    e200_host_show(&host, 0);
    host_key(&host, E200_KEY_CHAR, 'x', 0);
    CHECK(host_key(&host, E200_KEY_QUIT, 0, 0));
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    CHECK(host_key(&host, E200_KEY_F10, 0, E200_MOD_CTRL)); /* not while asking */
    CHECK_EQ(host.front, 0);
    CHECK(host_key(&host, E200_KEY_ESC, 0, 0));
    CHECK(!host.closing && !ta.ask_end);
    CHECK_EQ(host.front, 0);

    /* Closed from the terminal: the editor comes forward first. N there,
     * then F10 (End) on the terminal's question, ends the program. */
    e200_host_show(&host, 1);
    CHECK(host_key(&host, E200_KEY_QUIT, 0, 0));
    CHECK_EQ(host.front, 0);
    CHECK(host_key(&host, E200_KEY_CHAR, 'n', 0));
    CHECK(ta.ask_end);
    CHECK(!host_key(&host, E200_KEY_F10, 0, 0));
    CHECK(ta.ssh == NULL);
    e200_app_close(&app);
    e200_term_app_close(&ta);
    remove(known);
}

/* The app in front is kept in the front file and comes back from it. */
static void test_host_front_file(void)
{
    static const char file[] = "test_ssh_front.txt";
    remove(file);
    e200_app app;
    e200_term_app ta;
    CHECK(e200_app_open(&app, profile(), ".", "./test_ssh_note.md"));
    e200_term_app_init(&ta, profile(), &fake, target, NULL, known);

    e200_host host;
    e200_host_init(&host);
    e200_host_add(&host, &e200_editor_host_app, &app);
    e200_host_add(&host, &e200_term_host_app, &ta);
    e200_host_set_front_file(&host, file);
    CHECK(!e200_host_resume(&host)); /* no file yet */
    host_key(&host, E200_KEY_F10, 0, E200_MOD_CTRL);

    e200_host again;
    e200_host_init(&again);
    e200_host_add(&again, &e200_editor_host_app, &app);
    e200_host_add(&again, &e200_term_host_app, &ta);
    e200_host_set_front_file(&again, file);
    CHECK(e200_host_resume(&again));
    CHECK_EQ(again.front, 1);

    /* Back to the editor (Esc on the connect screen) is kept too. */
    host_key(&again, E200_KEY_ESC, 0, 0);
    CHECK_EQ(again.front, 0);
    e200_host_init(&host);
    e200_host_add(&host, &e200_editor_host_app, &app);
    e200_host_add(&host, &e200_term_host_app, &ta);
    e200_host_set_front_file(&host, file);
    CHECK(!e200_host_resume(&host));
    CHECK_EQ(host.front, 0);

    /* A damaged file or an unknown name is passed over. */
    FILE *f = fopen(file, "wb");
    CHECK(f != NULL);
    if (f) {
        fputs("esp200-front 1\nCalculator\n", f);
        fclose(f);
    }
    CHECK(!e200_host_resume(&host));
    CHECK_EQ(host.front, 0);

    e200_app_close(&app);
    e200_term_app_close(&ta);
    remove(file);
}

/* The launcher, the Apps and app keys, Ctrl+F10, and apps that close
 * (F8, F6 in the launcher) and open again. */
/* An app whose tick brings app 0 to the front, as Filer does when a note
 * from the server is ready. */
static e200_host *bringing_host;
static e200_host_result fake_key(void *self, const e200_key_event *ev)
{
    (void)self;
    (void)ev;
    return E200_HOST_STAY;
}
static void fake_render(void *self, e200_fb *fb)
{
    (void)self;
    (void)fb;
}
static bool quiet_tick(void *self, uint64_t now_ms, bool online)
{
    (void)self;
    (void)now_ms;
    (void)online;
    return false;
}
static bool bringing_tick(void *self, uint64_t now_ms, bool online)
{
    (void)now_ms;
    (void)online;
    bool *bring_now = self;
    if (!*bring_now) return false;
    *bring_now = false;
    e200_host_show(bringing_host, 0);
    return true;
}
static bool fake_wants(const void *self)
{
    (void)self;
    return false;
}

/* A tick that changes the app in front asks for the screen to be drawn. */
static void test_host_tick_brings(void)
{
    static const e200_host_app quiet = {.name = "Quiet",
                                        .key = fake_key,
                                        .render = fake_render,
                                        .tick = quiet_tick,
                                        .wants_tick = fake_wants};
    static const e200_host_app bringing = {.name = "Bringing",
                                           .key = fake_key,
                                           .render = fake_render,
                                           .tick = bringing_tick,
                                           .wants_tick = fake_wants};
    bool q = false, bring_now = false;
    e200_host host;
    e200_host_init(&host);
    bringing_host = &host;
    e200_host_add(&host, &quiet, &q);
    e200_host_add(&host, &bringing, &bring_now);
    e200_host_show(&host, 1);
    CHECK(!e200_host_tick(&host, 0, true));
    bring_now = true;
    CHECK(e200_host_tick(&host, 20, true));
    CHECK_EQ(host.front, 0);
    CHECK(!e200_host_tick(&host, 40, true));
}

static void test_host_launcher(void)
{
    remote_reset();
    remove(known);
    FILE *f = fopen("test_ssh_launch.md", "wb");
    CHECK(f != NULL);
    if (f) {
        fputs("saved\n", f);
        fclose(f);
    }
    e200_app app;
    e200_term_app ta;
    e200_launcher launcher;
    e200_host host;
    CHECK(e200_app_open(&app, profile(), ".", "./test_ssh_launch.md"));
    e200_term_app_init(&ta, profile(), &fake, target, NULL, known);
    e200_host_init(&host);
    e200_host_add(&host, &e200_editor_host_app, &app);
    e200_host_add(&host, &e200_term_host_app, &ta);
    e200_launcher_init(&launcher, &host, profile(), NULL);
    CHECK_EQ(e200_host_add(&host, &e200_launcher_host_app, &launcher), 2);
    CHECK_EQ(host.home, 2);
    int listed[E200_HOST_MAX_APPS];
    CHECK_EQ(e200_host_listed(&host, listed), 2);

    /* Apps shows the launcher, and from there goes back. */
    host_key(&host, E200_KEY_APPS, 0, 0);
    CHECK_EQ(host.front, 2);
    host_key(&host, E200_KEY_APPS, 0, 0);
    CHECK_EQ(host.front, 0);
    /* App keys in the launcher's order; Ctrl+F10 the app used last, never
     * the launcher. */
    host_key(&host, E200_KEY_APP2, 0, 0);
    CHECK_EQ(host.front, 1);
    host_key(&host, E200_KEY_APPS, 0, 0);
    host_key(&host, E200_KEY_APP1, 0, 0);
    CHECK_EQ(host.front, 0);
    host_key(&host, E200_KEY_F10, 0, E200_MOD_CTRL);
    CHECK_EQ(host.front, 1);
    host_key(&host, E200_KEY_F10, 0, E200_MOD_CTRL);
    CHECK_EQ(host.front, 0);
    host_key(&host, E200_KEY_APP7, 0, 0); /* no seventh app */
    CHECK_EQ(host.front, 0);

    /* The launcher's menus: Application, Open; Quit goes back; F1 help. */
    host_key(&host, E200_KEY_APPS, 0, 0);
    launcher.sel = 1;
    host_key(&host, E200_KEY_MENU, 0, 0);
    CHECK(launcher.menu.open);
    host_key(&host, E200_KEY_CHAR, 'a', 0);
    host_key(&host, E200_KEY_CHAR, 'o', 0);
    CHECK_EQ(host.front, 1);
    host_key(&host, E200_KEY_APPS, 0, 0);
    host_key(&host, E200_KEY_CHAR, 'q', E200_MOD_ALT); /* Alt+Q: Quit */
    CHECK_EQ(host.front, 2); /* Quit has no menu: Alt+Q does not leave */
    host_key(&host, E200_KEY_MENU, 0, 0);
    host_key(&host, E200_KEY_CHAR, 'q', 0);
    CHECK_EQ(host.front, 1);
    host_key(&host, E200_KEY_APPS, 0, 0);
    host_key(&host, E200_KEY_F1, 0, 0);
    CHECK(launcher.helping);
    host_key(&host, E200_KEY_ESC, 0, 0);
    CHECK(!launcher.helping);
    CHECK_EQ(host.front, 2);
    host_key(&host, E200_KEY_ESC, 0, 0);
    CHECK_EQ(host.front, 1);

    /* In the launcher: a letter opens its app, Esc goes back. */
    host_key(&host, E200_KEY_APPS, 0, 0);
    host_key(&host, E200_KEY_CHAR, 'T', 0);
    CHECK_EQ(host.front, 1);
    host_key(&host, E200_KEY_APPS, 0, 0);
    host_key(&host, E200_KEY_ESC, 0, 0);
    CHECK_EQ(host.front, 1);

    /* Ctrl+Q with unsaved text: the question, then N closes the editor and
     * shows the launcher; opening it again reads the note as saved. */
    host_key(&host, E200_KEY_APP1, 0, 0);
    host_key(&host, E200_KEY_CHAR, 'x', 0);
    CHECK(host_key(&host, E200_KEY_CHAR, 'q', E200_MOD_CTRL));
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    host_key(&host, E200_KEY_APPS, 0, 0); /* not while it asks */
    CHECK_EQ(host.front, 0);
    CHECK(host_key(&host, E200_KEY_CHAR, 'n', 0));
    CHECK_EQ(host.front, 2);
    CHECK(!host.apps[0].open);
    /* Ctrl+F10 passes over a closed app. */
    host_key(&host, E200_KEY_F10, 0, E200_MOD_CTRL);
    CHECK_EQ(host.front, 1);
    host_key(&host, E200_KEY_APP1, 0, 0);
    CHECK_EQ(host.front, 0);
    CHECK(host.apps[0].open);
    CHECK(!app.ed.modified);
    CHECK_EQ(e200_buf_len(&app.ed.buf), 6);

    /* F6 in the launcher closes the app chosen; a session is asked about
     * first, and Cancel keeps it. */
    host_session(&host, &ta);
    host_key(&host, E200_KEY_APPS, 0, 0);
    launcher.sel = 1;
    host_key(&host, E200_KEY_F6, 0, 0);
    CHECK_EQ(host.front, 1);
    CHECK(ta.ask_end);
    host_key(&host, E200_KEY_F9, 0, 0);
    CHECK(host.apps[1].open && ta.ssh != NULL);
    host_key(&host, E200_KEY_APPS, 0, 0);
    host_key(&host, E200_KEY_F6, 0, 0);
    host_key(&host, E200_KEY_CHAR, 'y', 0);
    CHECK_EQ(host.front, 2);
    CHECK(!host.apps[1].open && ta.ssh == NULL);
    /* Without a session it closes at once; opening it again shows the
     * connect screen. */
    host_key(&host, E200_KEY_APP2, 0, 0);
    CHECK_EQ(ta.mode, E200_TERM_APP_SETUP);
    host_key(&host, E200_KEY_APPS, 0, 0);
    host_key(&host, E200_KEY_F6, 0, 0);
    CHECK_EQ(host.front, 2);
    CHECK(!host.apps[1].open);

    /* Closing the window asks the open apps only, and ends the program. */
    CHECK(!host_key(&host, E200_KEY_QUIT, 0, 0));

    e200_app_close(&app);
    e200_term_app_close(&ta);
    remove("test_ssh_launch.md");
    remove(known);
}

/* ---- One connection for the shell and SFTP ------------------------------- */

static e200_ssh_state wait_state(e200_ssh *h, e200_ssh_state want)
{
    e200_ssh_state st = e200_ssh_poll(h, NULL);
    for (int i = 0; i < 400 && st != want; i++) {
        sleep_ms(5);
        st = e200_ssh_poll(h, NULL);
    }
    return st;
}

static bool wait_count(int *field, int want)
{
    for (int i = 0; i < 400; i++) {
        if (remote_int(field) == want) return true;
        sleep_ms(5);
    }
    return false;
}

/* Send a request and wait for its answer. */
static e200_sftp_req ask(e200_ssh *h, e200_sftp_op op, const char *path, const char *path2,
                         int handle, const void *data, size_t len, void *out)
{
    e200_sftp_req r;
    memset(&r, 0, sizeof r);
    r.op = op;
    snprintf(r.path, sizeof r.path, "%s", path ? path : "");
    snprintf(r.path2, sizeof r.path2, "%s", path2 ? path2 : "");
    r.handle = handle;
    r.len = len;
    unsigned id = e200_ssh_sftp_send(h, &r, data);
    CHECK(id != 0);
    r.err = E200_FS_IO;
    if (!id) return r;
    for (int i = 0; i < 400; i++) {
        if (e200_ssh_sftp_take(h, id, &r, out)) return r;
        sleep_ms(5);
    }
    CHECK(!"no answer");
    return r;
}

/* Trust the host and log in with the password. */
static void log_in(e200_ssh *h)
{
    CHECK_EQ(wait_state(h, E200_SSH_ASK_HOST), E200_SSH_ASK_HOST);
    e200_ssh_answer_host(h, true);
    CHECK_EQ(wait_state(h, E200_SSH_ASK_PASSWORD), E200_SSH_ASK_PASSWORD);
    e200_ssh_answer_secret(h, "secret");
}

static void make_root(void)
{
    pthread_mutex_lock(&R.lock);
    snprintf(R.root, sizeof R.root, "test_ssh_sftp_%d", (int)getpid());
    mkdir(R.root, 0755);
    pthread_mutex_unlock(&R.lock);
}

static void test_shared_connection(void)
{
    remote_reset();
    remove(known);
    make_root();
    e200_ssh_target t;
    CHECK(e200_ssh_parse_target(target, &t));
    int starts = remote_int(&R.starts), tries = remote_int(&R.password_tries);
    int sftp_starts = remote_int(&R.sftp_starts), sftp_stops = remote_int(&R.sftp_stops);
    int shell_closes = remote_int(&R.shell_closes), stops = remote_int(&R.stops);

    /* Filer connects first; the terminal joins while it is asked for the
     * password, sees the same question and answers it. */
    e200_ssh *f = e200_ssh_new_sftp(&fake, &t, NULL, known);
    CHECK_EQ(wait_state(f, E200_SSH_ASK_HOST), E200_SSH_ASK_HOST);
    e200_ssh_answer_host(f, true);
    CHECK_EQ(wait_state(f, E200_SSH_ASK_PASSWORD), E200_SSH_ASK_PASSWORD);
    e200_ssh *sh = e200_ssh_new(&fake, &t, NULL, known, 80, 24);
    CHECK(e200_ssh_same_connection(f, sh));
    CHECK_EQ(e200_ssh_poll(sh, NULL), E200_SSH_ASK_PASSWORD);
    e200_ssh_answer_secret(sh, "secret");
    CHECK_EQ(wait_state(f, E200_SSH_OPEN), E200_SSH_OPEN);
    CHECK_EQ(wait_state(sh, E200_SSH_OPEN), E200_SSH_OPEN);
    CHECK_EQ(remote_int(&R.starts), starts + 1);
    CHECK_EQ(remote_int(&R.password_tries), tries + 1);
    CHECK_EQ(remote_int(&R.sftp_starts), sftp_starts + 1);
    CHECK_EQ(remote_int(&R.cols), 80);
    CHECK(e200_ssh_take_change(f));

    /* Files. */
    char buf[64] = "";
    CHECK_EQ(ask(f, E200_SFTP_MKDIR, "/d", NULL, 0, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_MKDIR, "/d", NULL, 0, NULL, 0, NULL).err, E200_FS_EXISTS);
    e200_sftp_req r = ask(f, E200_SFTP_OPEN_WRITE, "/d/a.txt", NULL, 0, NULL, 0, NULL);
    CHECK_EQ(r.err, E200_FS_OK);
    int fh = r.handle;
    CHECK(fh > 0);
    CHECK_EQ(ask(f, E200_SFTP_WRITE, NULL, NULL, fh, "hello", 5, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_CLOSE, NULL, NULL, fh, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_CLOSE, NULL, NULL, fh, NULL, 0, NULL).err, E200_FS_IO);
    e200_sftp_req m;
    memset(&m, 0, sizeof m);
    m.op = E200_SFTP_SET_MTIME;
    strcpy(m.path, "/d/a.txt");
    m.mtime = 1000000000;
    unsigned id = e200_ssh_sftp_send(f, &m, NULL);
    for (int i = 0; i < 400 && !e200_ssh_sftp_take(f, id, &m, NULL); i++) sleep_ms(5);
    CHECK_EQ(m.err, E200_FS_OK);
    r = ask(f, E200_SFTP_STAT, "/d/a.txt", NULL, 0, NULL, 0, NULL);
    CHECK(r.err == E200_FS_OK && r.info.kind == E200_FS_FILE && r.info.size == 5);
    CHECK(r.info.mtime == 1000000000);
    CHECK_EQ(ask(f, E200_SFTP_RENAME, "/d/a.txt", "/d/b.txt", 0, NULL, 0, NULL).err, E200_FS_OK);
    r = ask(f, E200_SFTP_OPEN_WRITE, "/d/c.txt", NULL, 0, NULL, 0, NULL);
    CHECK_EQ(ask(f, E200_SFTP_CLOSE, NULL, NULL, r.handle, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_RENAME, "/d/b.txt", "/d/c.txt", 0, NULL, 0, NULL).err,
             E200_FS_EXISTS);
    CHECK_EQ(ask(f, E200_SFTP_REPLACE, "/d/b.txt", "/d/c.txt", 0, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_STAT, "/d/b.txt", NULL, 0, NULL, 0, NULL).err, E200_FS_MISSING);
    r = ask(f, E200_SFTP_OPENDIR, "/d", NULL, 0, NULL, 0, NULL);
    int dh = r.handle;
    r = ask(f, E200_SFTP_READDIR, NULL, NULL, dh, NULL, 0, NULL);
    CHECK(r.err == E200_FS_OK && !r.end && strcmp(r.name, "c.txt") == 0);
    CHECK(r.info.kind == E200_FS_FILE && r.info.size == 5);
    r = ask(f, E200_SFTP_READDIR, NULL, NULL, dh, NULL, 0, NULL);
    CHECK(r.err == E200_FS_OK && r.end);
    CHECK_EQ(ask(f, E200_SFTP_CLOSE, NULL, NULL, dh, NULL, 0, NULL).err, E200_FS_OK);
    r = ask(f, E200_SFTP_OPEN_READ, "/d/c.txt", NULL, 0, NULL, 0, NULL);
    fh = r.handle;
    r = ask(f, E200_SFTP_READ, NULL, NULL, fh, NULL, sizeof buf, buf);
    CHECK(r.err == E200_FS_OK && r.len == 5 && memcmp(buf, "hello", 5) == 0 && !r.end);
    r = ask(f, E200_SFTP_READ, NULL, NULL, fh, NULL, sizeof buf, buf);
    CHECK(r.err == E200_FS_OK && r.len == 0 && r.end);
    CHECK_EQ(ask(f, E200_SFTP_CLOSE, NULL, NULL, fh, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_OPEN_READ, "/none", NULL, 0, NULL, 0, NULL).err, E200_FS_MISSING);
    CHECK_EQ(ask(f, E200_SFTP_RMDIR, "/d", NULL, 0, NULL, 0, NULL).err, E200_FS_NOT_EMPTY);
    CHECK_EQ(ask(f, E200_SFTP_REMOVE, "/d/c.txt", NULL, 0, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_RMDIR, "/d", NULL, 0, NULL, 0, NULL).err, E200_FS_OK);
    CHECK_EQ(ask(f, E200_SFTP_RMDIR, "/d", NULL, 0, NULL, 0, NULL).err, E200_FS_MISSING);
    r = ask(f, E200_SFTP_REALPATH, ".", NULL, 0, NULL, 0, NULL);
    CHECK(r.err == E200_FS_OK && strcmp(r.name, "/home/me") == 0);
    CHECK_EQ(ask(f, E200_SFTP_READ, NULL, NULL, 99, NULL, 4, buf).err, E200_FS_IO);
    CHECK_EQ(e200_ssh_sftp_pending(f), 0);

    /* Each handle does its own: no shell bytes for Filer, no requests from
     * the terminal, and a READ or WRITE too long is refused. */
    CHECK_EQ(e200_ssh_sftp_send(sh, &r, NULL), 0u);
    CHECK(!e200_ssh_write(f, "x", 1));
    r.op = E200_SFTP_READ;
    r.len = E200_SFTP_DATA_MAX + 1;
    CHECK_EQ(e200_ssh_sftp_send(f, &r, NULL), 0u);

    /* The shell goes on beside it. */
    CHECK(e200_ssh_write(sh, "ls\r", 3));
    CHECK(wait_got("ls\r"));

    /* Filer leaves with a file open: it is closed for it and SFTP stops,
     * while the shell stays. */
    int closes = remote_int(&R.sftp_closes);
    r = ask(f, E200_SFTP_OPEN_WRITE, "/left-open", NULL, 0, NULL, 0, NULL);
    CHECK_EQ(r.err, E200_FS_OK);
    e200_ssh_free(f);
    CHECK(wait_count(&R.sftp_stops, sftp_stops + 1));
    CHECK_EQ(remote_int(&R.sftp_closes), closes + 1);
    CHECK_EQ(e200_ssh_poll(sh, NULL), E200_SSH_OPEN);

    /* Back again, on the same connection, without logging in. Handles of
     * before mean nothing now. */
    f = e200_ssh_new_sftp(&fake, &t, NULL, known);
    CHECK(e200_ssh_same_connection(f, sh));
    CHECK_EQ(wait_state(f, E200_SSH_OPEN), E200_SSH_OPEN);
    CHECK_EQ(remote_int(&R.sftp_starts), sftp_starts + 2);
    CHECK_EQ(ask(f, E200_SFTP_WRITE, NULL, NULL, r.handle, "x", 1, NULL).err, E200_FS_IO);
    CHECK_EQ(ask(f, E200_SFTP_REMOVE, "/left-open", NULL, 0, NULL, 0, NULL).err, E200_FS_OK);

    /* The terminal leaves and comes back the same way. */
    e200_ssh_free(sh);
    CHECK(wait_count(&R.shell_closes, shell_closes + 1));
    CHECK_EQ(ask(f, E200_SFTP_REALPATH, ".", NULL, 0, NULL, 0, NULL).err, E200_FS_OK);
    remote_reset();
    sh = e200_ssh_new(&fake, &t, NULL, known, 100, 30);
    CHECK(e200_ssh_same_connection(f, sh));
    CHECK_EQ(wait_state(sh, E200_SSH_OPEN), E200_SSH_OPEN);
    CHECK_EQ(remote_int(&R.cols), 100);
    CHECK_EQ(remote_int(&R.starts), starts + 1);
    char got[64];
    size_t n = 0;
    for (int i = 0; i < 400 && n < 9; i++) {
        n += e200_ssh_read(sh, got + n, sizeof got - 1 - n);
        sleep_ms(5);
    }
    got[n] = '\0';
    CHECK(strncmp(got, "Welcome", 7) == 0); /* this shell's greeting, nothing older */

    /* The shell ends; SFTP goes on. */
    CHECK(e200_ssh_write(sh, "exit\r", 5));
    CHECK_EQ(wait_state(sh, E200_SSH_CLOSED), E200_SSH_CLOSED);
    CHECK_EQ(e200_ssh_poll(f, NULL), E200_SSH_OPEN);
    CHECK_EQ(ask(f, E200_SFTP_STAT, "/", NULL, 0, NULL, 0, NULL).info.kind, E200_FS_DIR);
    /* The shell's handle gone, the connection stays for SFTP; it ends with
     * the last handle. (A connection from before may end meanwhile, so
     * count from here.) */
    e200_ssh_free(sh);
    sleep_ms(50);
    CHECK_EQ(e200_ssh_poll(f, NULL), E200_SSH_OPEN);
    stops = remote_int(&R.stops);
    e200_ssh_free(f);
    CHECK(wait_count(&R.stops, stops + 1));
    rmdir(R.root);
    remove(known);
}

static void test_sftp_failures(void)
{
    remote_reset();
    remove(known);
    make_root();
    e200_ssh_target t, other;
    CHECK(e200_ssh_parse_target(target, &t));
    other = t;
    strcpy(other.user, "other");

    /* No SFTP on the server. */
    pthread_mutex_lock(&R.lock);
    R.no_sftp = true;
    pthread_mutex_unlock(&R.lock);
    e200_ssh *f = e200_ssh_new_sftp(&fake, &t, NULL, known);
    log_in(f);
    e200_ssh_error err = E200_SSH_OK;
    CHECK_EQ(wait_state(f, E200_SSH_FAILED), E200_SSH_FAILED);
    e200_ssh_poll(f, &err);
    CHECK_EQ(err, E200_SSH_ERR_SFTP);
    e200_sftp_req r;
    memset(&r, 0, sizeof r);
    CHECK_EQ(e200_ssh_sftp_send(f, &r, NULL), 0u);
    e200_ssh_free(f);

    /* Another user is another connection. */
    remote_reset();
    f = e200_ssh_new_sftp(&fake, &t, NULL, known);
    e200_ssh *o = e200_ssh_new_sftp(&fake, &other, NULL, known);
    CHECK(!e200_ssh_same_connection(f, o));
    e200_ssh_free(o);

    /* The queue holds E200_SFTP_QUEUE requests; answers wait to be taken. */
    CHECK_EQ(wait_state(f, E200_SSH_ASK_PASSWORD), E200_SSH_ASK_PASSWORD); /* the host is known */
    e200_ssh_answer_secret(f, "secret");
    CHECK_EQ(wait_state(f, E200_SSH_OPEN), E200_SSH_OPEN);
    e200_ssh *sh = e200_ssh_new(&fake, &t, NULL, known, 80, 24);
    CHECK_EQ(wait_state(sh, E200_SSH_OPEN), E200_SSH_OPEN);
    pthread_mutex_lock(&R.lock);
    R.hold = true;
    pthread_mutex_unlock(&R.lock);
    unsigned ids[E200_SFTP_QUEUE];
    r.op = E200_SFTP_STAT;
    strcpy(r.path, "/");
    for (int i = 0; i < E200_SFTP_QUEUE; i++) {
        ids[i] = e200_ssh_sftp_send(f, &r, NULL);
        CHECK(ids[i] != 0);
    }
    CHECK_EQ(e200_ssh_sftp_send(f, &r, NULL), 0u);
    CHECK_EQ(e200_ssh_sftp_pending(f), E200_SFTP_QUEUE);
    CHECK(!e200_ssh_sftp_take(f, ids[0], &r, NULL));
    pthread_mutex_lock(&R.lock);
    R.hold = false;
    pthread_mutex_unlock(&R.lock);
    for (int i = E200_SFTP_QUEUE - 1; i >= 0; i--) {
        bool took = false;
        for (int k = 0; k < 400 && !(took = e200_ssh_sftp_take(f, ids[i], &r, NULL)); k++)
            sleep_ms(5);
        CHECK(took && r.err == E200_FS_OK && r.info.kind == E200_FS_DIR);
    }
    CHECK_EQ(e200_ssh_sftp_pending(f), 0);
    CHECK(!e200_ssh_sftp_take(f, ids[0], &r, NULL)); /* taken once */

    /* SFTP breaks: the request and the ones behind it answer LOST, the
     * handle fails, the shell goes on. */
    int sftp_stops = remote_int(&R.sftp_stops);
    pthread_mutex_lock(&R.lock);
    R.hold = true;
    pthread_mutex_unlock(&R.lock);
    strcpy(r.path, "/lost");
    unsigned lost = e200_ssh_sftp_send(f, &r, NULL);
    strcpy(r.path, "/");
    unsigned behind = e200_ssh_sftp_send(f, &r, NULL);
    pthread_mutex_lock(&R.lock);
    R.hold = false;
    pthread_mutex_unlock(&R.lock);
    CHECK_EQ(wait_state(f, E200_SSH_FAILED), E200_SSH_FAILED);
    e200_ssh_poll(f, &err);
    CHECK_EQ(err, E200_SSH_ERR_BROKEN);
    CHECK(e200_ssh_sftp_take(f, lost, &r, NULL) && r.err == E200_FS_LOST);
    CHECK(e200_ssh_sftp_take(f, behind, &r, NULL) && r.err == E200_FS_LOST);
    CHECK_EQ(remote_int(&R.sftp_stops), sftp_stops + 1);
    CHECK_EQ(e200_ssh_sftp_send(f, &r, NULL), 0u);
    CHECK_EQ(e200_ssh_poll(sh, NULL), E200_SSH_OPEN);
    e200_ssh_free(f);

    /* A new SFTP handle opens SFTP again on the same connection. */
    f = e200_ssh_new_sftp(&fake, &t, NULL, known);
    CHECK(e200_ssh_same_connection(f, sh));
    CHECK_EQ(wait_state(f, E200_SSH_OPEN), E200_SSH_OPEN);

    /* The session breaks: both handles fail, and a new handle does not
     * join the broken connection. */
    pthread_mutex_lock(&R.lock);
    R.broken = true;
    pthread_mutex_unlock(&R.lock);
    CHECK_EQ(wait_state(sh, E200_SSH_FAILED), E200_SSH_FAILED);
    e200_ssh_poll(sh, &err);
    CHECK_EQ(err, E200_SSH_ERR_BROKEN);
    CHECK_EQ(e200_ssh_poll(f, &err), E200_SSH_FAILED);
    CHECK_EQ(err, E200_SSH_ERR_BROKEN);
    pthread_mutex_lock(&R.lock);
    R.broken = false;
    pthread_mutex_unlock(&R.lock);
    o = e200_ssh_new(&fake, &t, NULL, known, 80, 24);
    CHECK(!e200_ssh_same_connection(o, f));
    e200_ssh_free(o);
    e200_ssh_free(sh);
    e200_ssh_free(f);
    rmdir(R.root);
    remove(known);
}

/* ---- Filer's window on the server (step 19d) ------------------------------ */

static uint64_t fake_now;

static bool filer_tick(e200_filer_app *fa)
{
    fake_now += 20;
    return e200_filer_host_app.tick(fa, fake_now, true);
}

static void filer_key(e200_filer_app *fa, e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    e200_filer_host_app.key(fa, &ev);
}

static void filer_type(e200_filer_app *fa, const char *s)
{
    const char *end = s + strlen(s);
    while (s < end) filer_key(fa, E200_KEY_CHAR, e200_utf8_next(&s, end), 0);
}

/* Tick until cond() holds, up to two seconds. */
static bool filer_until(e200_filer_app *fa, bool (*cond)(e200_filer_app *))
{
    for (int i = 0; i < 400; i++) {
        filer_tick(fa);
        if (cond(fa)) return true;
        sleep_ms(5);
    }
    return false;
}

static bool asking_host(e200_filer_app *fa)
{
    return fa->mode == E200_FILER_DIALOG && fa->spec.title && strcmp(fa->spec.title, "Host Key") == 0;
}

static bool asking_password(e200_filer_app *fa)
{
    return fa->mode == E200_FILER_DIALOG && fa->spec.title && strcmp(fa->spec.title, "Password") == 0;
}

static bool on_server_now(e200_filer_app *fa)
{
    return fa->remote_pane >= 0 && !fa->rgo;
}

static bool settled(e200_filer_app *fa)
{
    return !fa->rgo;
}

static bool error_shown(e200_filer_app *fa)
{
    return fa->mode == E200_FILER_DIALOG && fa->spec.title && strcmp(fa->spec.title, "Error") == 0;
}

static bool has_name(const e200_filer_pane *p, const char *name, e200_fs_kind kind)
{
    for (size_t i = 0; i < p->count; i++)
        if (strcmp(e200_filer_name(p, i), name) == 0) return p->items[i].info.kind == kind;
    return false;
}

static void choose(e200_filer_pane *p, const char *name)
{
    for (size_t i = 0; i < p->count; i++)
        if (strcmp(e200_filer_name(p, i), name) == 0) p->sel = i;
}

static void make_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

/* Every line of the rendered screen's status row is drawn without a
 * crash; the text itself is checked through the app's state. */
static void filer_render(e200_filer_app *fa)
{
    static uint8_t pixels[E200_FB_BYTES(640, 200)];
    e200_fb fb;
    e200_fb_init(&fb, pixels, sizeof pixels, 640, 200);
    e200_filer_host_app.render(fa, &fb);
}

static void test_filer_remote(int port)
{
    remote_reset();
    remove(known);
    make_root();
    char p[512], local[256];
    snprintf(local, sizeof local, "test_ssh_card_%d", (int)getpid());
    mkdir(local, 0755);
    snprintf(p, sizeof p, "%s/notes", local);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/home", R.root);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/home/me", R.root);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/home/me/sub", R.root);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/home/me/a.txt", R.root);
    make_file(p, "hello");
    snprintf(p, sizeof p, "%s/home/me/sub/日本語.md", R.root);
    make_file(p, "# メモ\n");
    char link[512];
    snprintf(link, sizeof link, "%s/home/me/ln", R.root);
    CHECK(symlink("sub", link) == 0);

    const char *aliases = "test_ssh_filer_aliases";
    char text[256];
    snprintf(text, sizeof text, "Host box\n  HostName 127.0.0.1\n  User me\n  Port %d\n", port);
    write_text(aliases, text);

    static e200_filer_app fa;
    e200_filer_app_init(&fa, profile(), NULL, local);
    e200_filer_app_set_ssh(&fa, &fake, NULL, known, aliases);
    e200_filer_host_app.shown(&fa);
    CHECK(has_name(&fa.pane[0], "notes", E200_FS_DIR));
    filer_render(&fa);

    /* F10: the hosts of the alias file; Down picks one, Enter connects. */
    filer_key(&fa, E200_KEY_F10, 0, 0);
    CHECK_EQ(fa.mode, E200_FILER_CONNECT);
    CHECK_EQ(fa.aliases->count, 1);
    filer_render(&fa);
    filer_key(&fa, E200_KEY_DOWN, 0, 0);
    CHECK(strcmp(fa.conn_text, "box") == 0);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(fa.mode, E200_FILER_MAIN);
    CHECK(fa.remote != NULL);

    /* The questions, as boxes. */
    CHECK(filer_until(&fa, asking_host));
    CHECK(strstr(fa.line[1], "SHA256:fakefingerprint") != NULL);
    filer_render(&fa);
    filer_key(&fa, E200_KEY_ENTER, 0, 0); /* Yes has the focus */
    CHECK(filer_until(&fa, asking_password));
    CHECK(fa.dlg.secret[0]);
    filer_type(&fa, "wrong");
    filer_render(&fa);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(fa.dlg.text[0][0] == '\0'); /* wiped */
    CHECK(filer_until(&fa, asking_password)); /* asked again */
    filer_type(&fa, "secret");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);

    /* In: the window shows the home directory, links followed. */
    CHECK(filer_until(&fa, on_server_now));
    e200_filer_pane *w = &fa.pane[0];
    CHECK_EQ(fa.remote_pane, 0);
    CHECK(strcmp(w->rel, "home/me") == 0);
    CHECK(has_name(w, "sub", E200_FS_DIR));
    CHECK(has_name(w, "a.txt", E200_FS_FILE));
    CHECK(has_name(w, "ln", E200_FS_DIR));
    choose(w, "ln");
    CHECK(w->items[w->sel].info.link);
    CHECK(w->items[0].up);
    CHECK(strcmp(w->fs->label, "Remote") == 0);
    filer_render(&fa);

    /* Moving about: Enter, Esc (the directory left is chosen), Goto. */
    choose(w, "sub");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, settled));
    CHECK(strcmp(w->rel, "home/me/sub") == 0);
    CHECK(has_name(w, "日本語.md", E200_FS_FILE));
    /* A note does not open without an editor on the host (19g has its
     * own tests). Copy and Delete ask. */
    choose(w, "日本語.md");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(fa.msg, "Only notes open from the server") == 0);
    filer_key(&fa, E200_KEY_F2, 0, 0);
    CHECK_EQ(fa.mode, E200_FILER_DIALOG);
    filer_key(&fa, E200_KEY_ESC, 0, 0);
    filer_key(&fa, E200_KEY_DELETE, 0, 0);
    CHECK_EQ(fa.mode, E200_FILER_DIALOG);
    filer_key(&fa, E200_KEY_ESC, 0, 0);
    CHECK_EQ(fa.mode, E200_FILER_MAIN);
    filer_key(&fa, E200_KEY_ESC, 0, 0);
    CHECK(filer_until(&fa, settled));
    CHECK(strcmp(w->rel, "home/me") == 0);
    CHECK(strcmp(e200_filer_name(w, w->sel), "sub") == 0);
    filer_key(&fa, E200_KEY_F5, 0, 0);
    filer_key(&fa, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
    filer_type(&fa, "/home");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, settled));
    CHECK(strcmp(w->rel, "home") == 0);
    /* A place that is not there: the window stays. */
    filer_key(&fa, E200_KEY_F5, 0, 0);
    filer_type(&fa, "/nowhere");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, error_shown));
    CHECK(strcmp(w->rel, "home") == 0);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);

    /* The other window stays on the card. */
    filer_key(&fa, E200_KEY_TAB, 0, 0);
    CHECK(fa.pane[1].fs == &e200_fs_local);
    /* F6 there: that window goes to the server, this one back to the card. */
    filer_key(&fa, E200_KEY_F6, 0, 0);
    CHECK(filer_until(&fa, on_server_now));
    CHECK_EQ(fa.remote_pane, 1);
    CHECK(fa.pane[0].fs == &e200_fs_local);
    CHECK(strcmp(fa.pane[1].rel, "home") == 0);
    /* F6 again: back to the card where it was. */
    filer_key(&fa, E200_KEY_F6, 0, 0);
    CHECK_EQ(fa.remote_pane, -1);
    CHECK(fa.pane[1].fs == &e200_fs_local);
    CHECK(fa.pane[1].rel[0] == '\0');
    filer_key(&fa, E200_KEY_F6, 0, 0);
    CHECK(filer_until(&fa, on_server_now));

    /* F10: Disconnect. */
    filer_key(&fa, E200_KEY_F10, 0, 0);
    CHECK(fa.remote == NULL);
    CHECK(fa.pane[1].fs == &e200_fs_local);
    CHECK(strcmp(fa.msg, "Disconnected") == 0);

    /* With the terminal on the host, Filer joins it: no question at all. */
    remote_reset();
    e200_ssh_target t;
    snprintf(text, sizeof text, "me@127.0.0.1:%d", port);
    CHECK(e200_ssh_parse_target(text, &t));
    e200_ssh *sh = e200_ssh_new(&fake, &t, NULL, known, 80, 24);
    CHECK_EQ(wait_state(sh, E200_SSH_ASK_PASSWORD), E200_SSH_ASK_PASSWORD);
    e200_ssh_answer_secret(sh, "secret");
    CHECK_EQ(wait_state(sh, E200_SSH_OPEN), E200_SSH_OPEN);
    int starts = remote_int(&R.starts);
    filer_key(&fa, E200_KEY_F10, 0, 0);
    CHECK(strcmp(fa.conn_text, "box") == 0); /* offered again */
    filer_key(&fa, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
    filer_type(&fa, text);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, on_server_now));
    CHECK_EQ(remote_int(&R.starts), starts);
    CHECK(strcmp(e200_remote_name(fa.remote), text) == 0);

    /* The connection breaks under a reading: the window is back on the
     * card and the box says so. */
    pthread_mutex_lock(&R.lock);
    R.sftp_lost = true;
    pthread_mutex_unlock(&R.lock);
    choose(&fa.pane[1], "sub");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, error_shown));
    CHECK(strcmp(fa.line[0], "Connection lost") == 0);
    CHECK(fa.remote == NULL);
    CHECK(fa.pane[1].fs == &e200_fs_local);
    CHECK_EQ(e200_ssh_poll(sh, NULL), E200_SSH_OPEN); /* the shell goes on */
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    e200_ssh_free(sh);

    /* A host that is not there, and one typed badly. */
    filer_key(&fa, E200_KEY_F10, 0, 0);
    filer_key(&fa, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
    filer_type(&fa, "nouser");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK_EQ(fa.mode, E200_FILER_CONNECT);
    CHECK(strcmp(fa.conn_msg, "Need user@host") == 0);
    filer_key(&fa, E200_KEY_ESC, 0, 0);
    CHECK_EQ(fa.mode, E200_FILER_MAIN);

    e200_filer_app_close(&fa);
    remove(aliases);
    remove(link);
    snprintf(p, sizeof p, "%s/home/me/sub/日本語.md", R.root);
    remove(p);
    snprintf(p, sizeof p, "%s/home/me/a.txt", R.root);
    remove(p);
    snprintf(p, sizeof p, "%s/home/me/sub", R.root);
    rmdir(p);
    snprintf(p, sizeof p, "%s/home/me", R.root);
    rmdir(p);
    snprintf(p, sizeof p, "%s/home", R.root);
    rmdir(p);
    rmdir(R.root);
    snprintf(p, sizeof p, "%s/notes", local);
    rmdir(p);
    rmdir(local);
    remove(known);
}

/* ---- Filer's jobs to and from the server (step 19e) ------------------------ */

static bool job_over(e200_filer_app *fa)
{
    return !fa->job && fa->mode == E200_FILER_MAIN && !fa->rgo && !fa->pend;
}

static bool remote_idle(e200_filer_app *fa)
{
    return fa->remote && !e200_remote_busy(fa->remote) && !fa->rgo;
}

/* Run until the job ends, answering nothing: up to ten seconds. */
static bool job_until_over(e200_filer_app *fa)
{
    for (int i = 0; i < 2000; i++) {
        filer_tick(fa);
        if (job_over(fa)) return true;
        if (fa->mode == E200_FILER_DIALOG) return false; /* a question or an error */
        sleep_ms(5);
    }
    return false;
}

static void put_tree(const char *base)
{
    char p[1024];
    snprintf(p, sizeof p, "%s/vault", base);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/vault/日記", base);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/vault/日記/今日のメモ.md", base);
    make_file(p, "# 今日\n晴れ\n");
    snprintf(p, sizeof p, "%s/vault/notes.md", base);
    make_file(p, "notes\n");
    snprintf(p, sizeof p, "%s/vault/big.bin", base);
    FILE *f = fopen(p, "wb");
    for (int i = 0; f && i < 300000; i++) fputc((i * 31 + 7) % 251, f);
    if (f) fclose(f);
    const char *files[] = {"vault/日記/今日のメモ.md", "vault/notes.md", "vault/big.bin"};
    for (int i = 0; i < 3; i++) {
        snprintf(p, sizeof p, "%s/%s", base, files[i]);
        struct timespec times[2] = {{1600000000 + i, 0}, {1600000000 + i, 0}};
        utimensat(AT_FDCWD, p, times, 0);
    }
}

/* The same bytes and modification time. */
static bool same_file(const char *a, const char *b)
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

static bool same_tree(const char *a, const char *b)
{
    const char *files[] = {"vault/日記/今日のメモ.md", "vault/notes.md", "vault/big.bin"};
    for (int i = 0; i < 3; i++) {
        char x[1024], y[1024];
        snprintf(x, sizeof x, "%s/%s", a, files[i]);
        snprintf(y, sizeof y, "%s/%s", b, files[i]);
        if (!same_file(x, y)) {
            fprintf(stderr, "differs: %s\n", files[i]);
            return false;
        }
    }
    return true;
}

/* No ".NAME.e200part" anywhere below dir. */
static bool no_part_files(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return true;
    bool ok = true;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (strstr(de->d_name, ".e200part")) ok = false;
        char p[1024];
        snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
        struct stat st;
        if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode) && !no_part_files(p)) ok = false;
    }
    closedir(d);
    return ok;
}

static void rm_rf(const char *path)
{
    DIR *d = opendir(path);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char p[1024];
            snprintf(p, sizeof p, "%s/%s", path, de->d_name);
            rm_rf(p);
        }
        closedir(d);
        rmdir(path);
    } else {
        unlink(path);
    }
}

static void test_filer_remote_jobs(int port)
{
    remote_reset();
    remove(known);
    make_root();
    char card[256], p[1024], home[600], back[600];
    snprintf(card, sizeof card, "test_ssh_card19e_%d", (int)getpid());
    rm_rf(card);
    mkdir(card, 0755);
    put_tree(card);
    snprintf(p, sizeof p, "%s/back", card);
    mkdir(p, 0755);
    snprintf(back, sizeof back, "%s/back", card);
    snprintf(p, sizeof p, "%s/home", R.root);
    mkdir(p, 0755);
    snprintf(home, sizeof home, "%s/home/me", R.root);
    mkdir(home, 0755);

    const char *aliases = "test_ssh_filer19e_aliases";
    char text[256];
    snprintf(text, sizeof text, "Host box\n  HostName 127.0.0.1\n  User me\n  Port %d\n", port);
    write_text(aliases, text);
    static e200_filer_app fa;
    e200_filer_app_init(&fa, profile(), NULL, card);
    e200_filer_app_set_ssh(&fa, &fake, NULL, known, aliases);
    e200_filer_host_app.shown(&fa);
    filer_key(&fa, E200_KEY_F10, 0, 0);
    filer_key(&fa, E200_KEY_DOWN, 0, 0);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, asking_host));
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, asking_password));
    filer_type(&fa, "secret");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, on_server_now));
    e200_filer_pane *srv = &fa.pane[0], *loc = &fa.pane[1];

    /* Upload: the card's window, the vault, F2, Enter (to /home/me). */
    filer_key(&fa, E200_KEY_TAB, 0, 0);
    choose(loc, "vault");
    filer_key(&fa, E200_KEY_F2, 0, 0);
    CHECK_EQ(fa.mode, E200_FILER_DIALOG);
    CHECK(strcmp(e200_dialog_text(&fa.dlg, 1), "/home/me") == 0);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(job_until_over(&fa));
    CHECK(strstr(fa.msg, "Copied 3") != NULL);
    CHECK(same_tree(card, home));
    CHECK(no_part_files(home));
    CHECK(has_name(srv, "vault", E200_FS_DIR)); /* the server's window read again */

    /* Download into card/back: the server's window, the vault, F2. */
    loc->sel = 0;
    choose(loc, "back");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(loc->rel, "back") == 0);
    filer_key(&fa, E200_KEY_TAB, 0, 0);
    choose(srv, "vault");
    filer_key(&fa, E200_KEY_F2, 0, 0);
    CHECK(strcmp(e200_dialog_text(&fa.dlg, 1), "/back") == 0);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(job_until_over(&fa));
    CHECK(same_tree(card, back)); /* the round trip: the same bytes and times */
    CHECK(no_part_files(back));
    CHECK(has_name(loc, "vault", E200_FS_DIR));

    /* Backup of the card's vault to the server, twice: the second copies
     * nothing. Its target is made on the server. */
    filer_key(&fa, E200_KEY_TAB, 0, 0);
    filer_key(&fa, E200_KEY_ESC, 0, 0); /* up to the card's top */
    choose(loc, "vault");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(loc->rel, "vault") == 0);
    for (int round = 0; round < 2; round++) {
        filer_key(&fa, E200_KEY_CHAR, 'f', E200_MOD_ALT);
        filer_key(&fa, E200_KEY_CHAR, 'b', 0);
        CHECK_EQ(fa.mode, E200_FILER_DIALOG);
        filer_key(&fa, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
        filer_type(&fa, "/home/me/backups/vault");
        filer_key(&fa, E200_KEY_CHAR, 'm', E200_MOD_ALT); /* Modified files only */
        filer_key(&fa, E200_KEY_F10, 0, 0);
        CHECK(job_until_over(&fa));
        if (round == 0) CHECK(strcmp(fa.msg, "Backed up 3 files") == 0);
        else CHECK(strcmp(fa.msg, "Backed up 0, 3 unchanged") == 0);
    }
    snprintf(p, sizeof p, "%s/backups/vault/日記/今日のメモ.md", home);
    char q[1024];
    snprintf(q, sizeof q, "%s/vault/日記/今日のメモ.md", card);
    CHECK(same_file(p, q));

    /* On the server: Create Dir, Rename, Delete. */
    filer_key(&fa, E200_KEY_TAB, 0, 0);
    filer_key(&fa, E200_KEY_CHAR, 'f', E200_MOD_ALT);
    filer_key(&fa, E200_KEY_CHAR, 't', 0);
    filer_type(&fa, "新しい");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(job_until_over(&fa));
    CHECK(has_name(srv, "新しい", E200_FS_DIR));
    CHECK(strcmp(e200_filer_name(srv, srv->sel), "新しい") == 0);
    filer_key(&fa, E200_KEY_CHAR, 'f', E200_MOD_ALT);
    filer_key(&fa, E200_KEY_CHAR, 'n', 0);
    filer_key(&fa, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
    filer_type(&fa, "renamed");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(job_until_over(&fa));
    CHECK(has_name(srv, "renamed", E200_FS_DIR) && !has_name(srv, "新しい", E200_FS_DIR));
    /* A name already used is refused. */
    filer_key(&fa, E200_KEY_CHAR, 'f', E200_MOD_ALT);
    filer_key(&fa, E200_KEY_CHAR, 'n', 0);
    filer_key(&fa, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
    filer_type(&fa, "vault");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    for (int i = 0; i < 400 && !error_shown(&fa); i++) {
        filer_tick(&fa);
        sleep_ms(5);
    }
    CHECK(strcmp(fa.line[0], "Name already used") == 0);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    choose(srv, "vault");
    filer_key(&fa, E200_KEY_DELETE, 0, 0);
    filer_key(&fa, E200_KEY_F10, 0, 0);
    CHECK(job_until_over(&fa));
    snprintf(p, sizeof p, "%s/vault", home);
    struct stat st;
    CHECK(stat(p, &st) != 0);
    CHECK(!has_name(srv, "vault", E200_FS_DIR));

    /* Stopped half way up: nothing half written on the server once the
     * remote has caught up. */
    filer_key(&fa, E200_KEY_TAB, 0, 0);
    filer_key(&fa, E200_KEY_ESC, 0, 0);
    choose(loc, "vault");
    filer_key(&fa, E200_KEY_F2, 0, 0);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    for (int i = 0; i < 2000 && fa.mode == E200_FILER_JOB; i++) {
        filer_tick(&fa);
        e200_fsjob_progress pr;
        e200_fsjob_progress_of(fa.job, &pr);
        if (pr.bytes_done > 0 && pr.bytes_done < pr.bytes_total) break;
    }
    CHECK_EQ(fa.mode, E200_FILER_JOB);
    filer_key(&fa, E200_KEY_ESC, 0, 0);
    CHECK(strcmp(fa.msg, "Stopped") == 0);
    CHECK(filer_until(&fa, remote_idle));
    CHECK(no_part_files(home));

    /* The connection drops during a copy each way: an error, and nothing
     * half written on the card; on the server what was being written is
     * a temporary name, removed when the directory is next listed. */
    rm_rf(back);
    mkdir(back, 0755);
    choose(loc, "vault");
    filer_key(&fa, E200_KEY_F2, 0, 0);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    for (int i = 0; i < 2000 && fa.mode == E200_FILER_JOB; i++) {
        filer_tick(&fa);
        e200_fsjob_progress pr;
        e200_fsjob_progress_of(fa.job, &pr);
        if (pr.bytes_done > 0) break;
    }
    pthread_mutex_lock(&R.lock);
    R.sftp_lost = true;
    pthread_mutex_unlock(&R.lock);
    /* The job's box, the connection's box: in either order. */
    CHECK(filer_until(&fa, error_shown));
    CHECK(strcmp(fa.line[0], "Connection lost") == 0);
    for (int i = 0; i < 400 && (fa.remote || error_shown(&fa)); i++) {
        if (error_shown(&fa)) filer_key(&fa, E200_KEY_ENTER, 0, 0);
        filer_tick(&fa);
        sleep_ms(5);
    }
    CHECK(fa.remote == NULL);
    CHECK(!fa.job);
    pthread_mutex_lock(&R.lock);
    R.sftp_lost = false;
    pthread_mutex_unlock(&R.lock);
    /* Again on a fresh connection: the listing clears the leftover. */
    filer_key(&fa, E200_KEY_F10, 0, 0);
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, asking_password));
    filer_type(&fa, "secret");
    filer_key(&fa, E200_KEY_ENTER, 0, 0);
    CHECK(filer_until(&fa, on_server_now));
    CHECK(filer_until(&fa, remote_idle));
    if (fa.remote_pane < 0) return;
    srv = &fa.pane[fa.remote_pane];
    if (has_name(srv, "vault", E200_FS_DIR)) {
        choose(srv, "vault");
        fa.active = fa.remote_pane;
        filer_key(&fa, E200_KEY_ENTER, 0, 0);
        CHECK(filer_until(&fa, settled));
        CHECK(filer_until(&fa, remote_idle));
        snprintf(p, sizeof p, "%s/vault", home);
        CHECK(no_part_files(p));
    }

    /* Down from the server with the connection dropping. */
    {
        int si = fa.remote_pane;
        fa.active = si;
        filer_key(&fa, E200_KEY_ESC, 0, 0);
        CHECK(filer_until(&fa, settled));
        srv = &fa.pane[si];
        CHECK(has_name(srv, "backups", E200_FS_DIR));
        choose(srv, "backups");
        loc = &fa.pane[1 - si];
        filer_key(&fa, E200_KEY_F2, 0, 0);
        filer_key(&fa, E200_KEY_CHAR, 'u', E200_MOD_CTRL);
        filer_type(&fa, "/back");
        filer_key(&fa, E200_KEY_ENTER, 0, 0);
        for (int i = 0; i < 2000 && fa.mode == E200_FILER_JOB; i++) {
            filer_tick(&fa);
            e200_fsjob_progress pr;
            e200_fsjob_progress_of(fa.job, &pr);
            if (pr.bytes_done > 0) break;
        }
        pthread_mutex_lock(&R.lock);
        R.sftp_lost = true;
        pthread_mutex_unlock(&R.lock);
        CHECK(filer_until(&fa, error_shown));
        CHECK(no_part_files(back));
        filer_key(&fa, E200_KEY_ENTER, 0, 0);
        pthread_mutex_lock(&R.lock);
        R.sftp_lost = false;
        pthread_mutex_unlock(&R.lock);
    }

    e200_filer_app_close(&fa);
    remove(aliases);
    rm_rf(card);
    rm_rf(R.root);
    remove(known);
}

int main(void)
{
    /* Everything this test writes goes in a folder of its own, not the
     * build folder that other tests (the editor's, the vault's) use as
     * their notes' root while running beside it. */
    char base[512];
    const char *tmp = getenv("TMPDIR");
    snprintf(base, sizeof base, "%s/e200sshXXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(base) || chdir(base) != 0) {
        perror("test folder");
        return 1;
    }
    static int listener = -1;
    int port = listen_port(&listener);
    CHECK(port > 0);
    pthread_t acc;
    pthread_create(&acc, NULL, acceptor, &listener);
    pthread_detach(acc);
    snprintf(target, sizeof target, "me@127.0.0.1:%d", port);
    snprintf(known, sizeof known, "test_ssh_known_%d", (int)getpid());

    /* A port nothing listens on: bind one and close it again. */
    int dead_fd = -1;
    int dead = listen_port(&dead_fd);
    close(dead_fd);

    e200_dict *d = e200_dict_open(E200_TEST_DICT);
    e200_kkc *kkc = e200_kkc_new(d);
    CHECK(kkc != NULL);

    test_targets();
    test_known_hosts();
    test_aliases();
    test_alias_session(port);
    test_session(kkc);
    test_refuse_and_passphrase();
    test_no_ssh_and_no_server(dead);
    test_editor_switch();
    test_host_closing();
    test_host_front_file();
    test_host_tick_brings();
    test_host_launcher();
    test_shared_connection();
    test_sftp_failures();
    test_filer_remote(port);
    test_filer_remote_jobs(port);

    e200_kkc_free(kkc);
    e200_dict_close(d);
    close(listener);
    sleep_ms(50); /* let the workers finish */
    if (chdir("/") == 0) rm_rf(base);
    return check_report("test_ssh");
}
