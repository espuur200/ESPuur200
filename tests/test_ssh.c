/* The SSH client and the terminal app, run against a stand-in for the
 * target's SSH: a real TCP connection to a local listener, with a fake
 * session that echoes what is typed like a shell on a tty. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "e200/app.h"
#include "e200/host.h"
#include "e200/launcher.h"
#include "e200/term_app.h"
#include "e200/dict.h"
#include "e200/kkc.h"
#include "e200/ssh.h"
#include "e200/term_app.h"
#include "e200/utf8.h"

/* ---- The stand-in remote side ------------------------------------------- */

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
    int stops;
} R = {.lock = PTHREAD_MUTEX_INITIALIZER};

static void remote_reset(void)
{
    pthread_mutex_lock(&R.lock);
    strcpy(R.fp, "SHA256:fakefingerprint");
    R.to_n = R.got_n = 0;
    R.closed = false;
    R.cols = R.rows = R.resizes = 0;
    R.password_tries = 0;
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
    bool closed = R.closed;
    pthread_mutex_unlock(&R.lock);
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

static const e200_ssh_ops fake = {f_start, f_host_key, f_methods, f_key,    f_password,
                                  f_shell, f_read,     f_write,   f_resize, f_stop};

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
    for (int i = 0; i < 100 && remote_int(&R.resizes) == 0; i++) sleep_ms(5);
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

int main(void)
{
    int listener = -1;
    int port = listen_port(&listener);
    CHECK(port > 0);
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
    test_host_launcher();

    e200_kkc_free(kkc);
    e200_dict_close(d);
    close(listener);
    sleep_ms(50); /* let the workers finish */
    return check_report("test_ssh");
}
