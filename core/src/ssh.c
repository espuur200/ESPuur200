#define _POSIX_C_SOURCE 200809L

#include "e200/ssh.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "e200/net.h"

#define CONNECT_TIMEOUT_MS 15000
/* How long a failed connect is tried again, or 0 not to. A target whose
 * network may still be coming up sets it (the device's e200core
 * component: a key that ends idle brings Wi-Fi back, and with the tailnet
 * that takes some 15 s, so Enter on the connect screen would fail). */
#ifndef E200_SSH_CONNECT_RETRY_MS
#define E200_SSH_CONNECT_RETRY_MS 0
#endif
#define CONNECT_PAUSE_MS 500
#define STEP_TIMEOUT_MS 15000
#define POLL_MS 15        /* longest a typed key waits before it is sent */
#define IN_MAX 16384      /* bytes from the shell not yet taken */
#define LOGIN_TRIES 3
/* The worker's stack in bytes, or 0 for the platform's default. A target
 * with small default stacks sets it (the device's e200core component). */
#ifndef E200_SSH_STACK
#define E200_SSH_STACK 0
#endif
#define READ_MAX 4096     /* bytes read from the shell at a time */
#define LOST_STOP_MS 1000 /* for closing an SFTP channel that broke */
#define SFTP_BUSY_MS 200  /* after a file request, the shell is read briefly this long */
#define SFTP_HOLD_MS 2000 /* and the device told files are moving (ops->sftp_busy) this long */

/* ---- Targets ------------------------------------------------------------- */

static bool plain_text(const char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s <= 0x20 || *s == 0x7F) return false;
    return true;
}

static bool copy_part(char *dst, size_t cap, const char *src, size_t n)
{
    if (n == 0 || n >= cap) return false;
    memcpy(dst, src, n);
    dst[n] = '\0';
    return true;
}

bool e200_ssh_parse_target(const char *text, e200_ssh_target *out)
{
    memset(out, 0, sizeof *out);
    if (!text || !plain_text(text)) return false;
    const char *at = strrchr(text, '@');
    if (!at || !copy_part(out->user, sizeof out->user, text, (size_t)(at - text))) return false;
    const char *h = at + 1, *port = NULL;
    size_t host_len;
    if (*h == '[') {
        const char *close = strchr(h, ']');
        if (!close) return false;
        h++;
        host_len = (size_t)(close - h);
        if (close[1] == ':') port = close + 2;
        else if (close[1] != '\0') return false;
    } else {
        const char *colon = strchr(h, ':');
        if (colon && strchr(colon + 1, ':')) return false; /* a bare v6 address */
        host_len = colon ? (size_t)(colon - h) : strlen(h);
        if (colon) port = colon + 1;
    }
    if (!copy_part(out->host, sizeof out->host, h, host_len)) return false;
    if (port) {
        size_t n = strlen(port);
        if (n == 0 || n > 5 || strspn(port, "0123456789") != n || atoi(port) == 0 ||
            atoi(port) > 65535)
            return false;
        memcpy(out->port, port, n + 1);
    } else {
        strcpy(out->port, "22");
    }
    return true;
}

/* host:port, with brackets around an address that has colons of its own. */
static void host_port(const e200_ssh_target *t, char *out, size_t cap)
{
    if (strchr(t->host, ':'))
        snprintf(out, cap, "[%s]:%s", t->host, t->port);
    else
        snprintf(out, cap, "%s:%s", t->host, t->port);
}

void e200_ssh_target_text(const e200_ssh_target *t, char *out, size_t cap)
{
    char hp[E200_SSH_HOST_MAX + 12];
    if (strcmp(t->port, "22") == 0) {
        if (strchr(t->host, ':'))
            snprintf(hp, sizeof hp, "[%s]", t->host);
        else
            snprintf(hp, sizeof hp, "%s", t->host);
    } else {
        host_port(t, hp, sizeof hp);
    }
    snprintf(out, cap, "%s@%s", t->user, hp);
}

/* ---- Host aliases -------------------------------------------------------- */

static bool is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool same_word(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (lower(*a) != lower(*b)) return false;
    return *a == *b;
}

/* Set a field unless it already has a value: the first value wins. */
static void first_value(char *dst, size_t cap, const char *value)
{
    if (dst[0] || strlen(value) >= cap) return;
    strcpy(dst, value);
}

static void expand_home(char *dst, size_t cap, const char *value)
{
    const char *home = getenv("HOME");
    if (value[0] == '~' && value[1] == '/' && home && *home)
        snprintf(dst, cap, "%s%s", home, value + 1);
    else
        snprintf(dst, cap, "%s", value);
}

static void apply(e200_ssh_alias *e, const char *key, const char *value)
{
    if (same_word(key, "HostName")) {
        first_value(e->host, sizeof e->host, value);
    } else if (same_word(key, "User")) {
        first_value(e->user, sizeof e->user, value);
    } else if (same_word(key, "Port")) {
        size_t n = strlen(value);
        if (n > 0 && n <= 5 && strspn(value, "0123456789") == n && atoi(value) > 0 &&
            atoi(value) <= 65535)
            first_value(e->port, sizeof e->port, value);
    } else if (same_word(key, "IdentityFile")) {
        char path[E200_SSH_PATH_MAX];
        expand_home(path, sizeof path, value);
        first_value(e->key_file, sizeof e->key_file, path);
    } else if (same_word(key, "ProxyJump") || same_word(key, "ProxyCommand")) {
        if (!same_word(value, "none")) e->proxy = true;
    }
}

bool e200_ssh_aliases_load(e200_ssh_aliases *a, const char *path)
{
    memset(a, 0, sizeof *a);
    if (!path) return true;
    FILE *f = fopen(path, "r");
    if (!f) return errno == ENOENT;

    /* The entries the lines apply to: [from, to) in items, plus `any`. */
    int from = 0, to = 0;
    bool to_any = true;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (is_blank(*p)) p++;
        if (*p == '\0' || *p == '#') continue;
        char *key = p;
        while (*p && !is_blank(*p) && *p != '=') p++;
        if (*p) *p++ = '\0';
        while (is_blank(*p) || *p == '=') p++;
        char *value = p;
        size_t n = strlen(value);
        while (n > 0 && is_blank(value[n - 1])) value[--n] = '\0';
        if (n >= 2 && value[0] == '"' && value[n - 1] == '"') {
            value[n - 1] = '\0';
            value++;
        }

        if (same_word(key, "Host")) {
            from = to = a->count;
            to_any = false;
            for (char *name = strtok(value, " \t"); name; name = strtok(NULL, " \t")) {
                if (strcmp(name, "*") == 0) {
                    to_any = true;
                } else if (!strpbrk(name, "*?!") && strlen(name) < E200_SSH_ALIAS_MAX &&
                           a->count < E200_SSH_ALIASES_MAX) {
                    e200_ssh_alias *e = &a->items[a->count++];
                    memset(e, 0, sizeof *e);
                    strcpy(e->alias, name);
                }
            }
            to = a->count;
        } else if (same_word(key, "Match")) {
            from = to = a->count; /* not understood: what follows applies to nothing */
            to_any = false;
        } else {
            for (int i = from; i < to; i++) apply(&a->items[i], key, value);
            if (to_any) apply(&a->any, key, value);
        }
    }
    fclose(f);
    return true;
}

e200_ssh_resolve_result e200_ssh_resolve(const e200_ssh_aliases *a, const char *text,
                                         const char *default_key, e200_ssh_target *out,
                                         char *key_file, size_t key_cap)
{
    /* Read the text with a stand-in user when none was typed. */
    char with_user[E200_SSH_HOST_MAX + E200_SSH_USER_MAX + 16];
    bool typed_user = text && strchr(text, '@');
    snprintf(with_user, sizeof with_user, "%s%s", typed_user ? "" : "-@", text ? text : "");
    e200_ssh_target t;
    if (!e200_ssh_parse_target(with_user, &t)) return E200_SSH_BAD_TEXT;
    if (!typed_user) t.user[0] = '\0';
    const char *tail = strrchr(with_user, '@') + 1;
    bool typed_port = strchr(tail, ']') ? strstr(tail, "]:") != NULL : strchr(tail, ':') != NULL;

    const e200_ssh_alias *e = NULL;
    for (int i = 0; a && i < a->count; i++)
        if (strcmp(a->items[i].alias, t.host) == 0) {
            e = &a->items[i];
            break;
        }
    static const e200_ssh_alias none;
    const e200_ssh_alias *any = a ? &a->any : &none;
    if (!e) e = &none;
    if (e->proxy || any->proxy) return E200_SSH_PROXY;

    if (e->host[0]) snprintf(t.host, sizeof t.host, "%s", e->host);
    if (!t.user[0]) snprintf(t.user, sizeof t.user, "%s", e->user[0] ? e->user : any->user);
    if (!typed_port && (e->port[0] || any->port[0]))
        snprintf(t.port, sizeof t.port, "%s", e->port[0] ? e->port : any->port);
    if (!t.user[0]) return E200_SSH_NEED_USER;

    const char *key = e->key_file[0] ? e->key_file : any->key_file[0] ? any->key_file : default_key;
    snprintf(key_file, key_cap, "%s", key ? key : "");
    *out = t;
    return E200_SSH_RESOLVED;
}

/* ---- Known hosts --------------------------------------------------------- */

e200_host_check e200_known_hosts_check(const char *path, const char *host_port_text,
                                       const char *type, const char *fp)
{
    if (!path) return E200_HOST_UNKNOWN;
    FILE *f = fopen(path, "r");
    if (!f) return E200_HOST_UNKNOWN;
    char line[512];
    e200_host_check result = E200_HOST_UNKNOWN;
    while (fgets(line, sizeof line, f)) {
        char h[256], t[64], k[160];
        if (line[0] == '#') continue;
        if (sscanf(line, "%255s %63s %159s", h, t, k) != 3) continue;
        if (strcmp(h, host_port_text) != 0 || strcmp(t, type) != 0) continue;
        if (strcmp(k, fp) == 0) {
            result = E200_HOST_KNOWN;
            break;
        }
        result = E200_HOST_CHANGED;
    }
    fclose(f);
    return result;
}

bool e200_known_hosts_add(const char *path, const char *host_port_text, const char *type,
                          const char *fp)
{
    if (!path) return false;
    FILE *f = fopen(path, "a");
    if (!f) return false;
    bool ok = fprintf(f, "%s %s %s\n", host_port_text, type, fp) > 0;
    return fclose(f) == 0 && ok;
}

/* ---- Connections --------------------------------------------------------- *
 *
 * A connection (conn) is one TCP connection and SSH session, run by one
 * worker thread. It has a slot for a shell and one for SFTP; a handle
 * (e200_ssh) owns one slot. Each new owner of a slot bumps its generation,
 * and the worker, seeing a slot whose channel it opened for another
 * generation, closes that channel (and the files open on it) before it
 * serves the new owner, so nothing of one owner reaches the next.
 *
 * Locks: the list's, then a connection's. The worker alone calls the ops
 * and touches `files`. */

typedef enum { SLOT_SHELL = 0, SLOT_SFTP = 1, SLOTS = 2 } slot_kind;
typedef enum { CH_PENDING = 0, CH_OPEN, CH_CLOSED, CH_FAILED } ch_status;

typedef struct {
    bool owned;
    unsigned gen; /* bumped for each new owner */
    ch_status status;
    e200_ssh_error error;
    bool changed;
    /* The channel the worker has open, and for which generation. */
    bool opened;
    unsigned opened_gen;
} slot;

typedef struct {
    bool used, busy, done;
    unsigned id, gen;
    e200_sftp_req req;
    void *data; /* WRITE's bytes or READ's room */
} queued;

typedef struct conn conn;

struct conn {
    conn *next; /* in the list of connections, under list_lock */
    const e200_ssh_ops *ops;
    e200_ssh_target target;
    char key_file[E200_SSH_PATH_MAX];
    char known_hosts[E200_SSH_PATH_MAX];
    bool has_known_hosts;

    pthread_mutex_t lock;
    pthread_cond_t wake;
    int refs;   /* the handles and the worker */
    bool ended; /* the worker is finishing: no one may join */

    /* The connection's: CONNECTING, ASK_*, OPEN once logged in, FAILED. */
    e200_ssh_state state;
    e200_ssh_error error;
    slot slots[SLOTS];

    char host_type[E200_SSH_TYPE_MAX], host_fp[E200_SSH_FP_MAX];
    int host_answer; /* 0 waiting, 1 trusted, -1 refused */
    char secret[E200_SSH_SECRET_MAX];
    int secret_answer; /* 0 waiting, 1 given, -1 none */

    /* The shell. */
    unsigned char in[IN_MAX];
    size_t in_len;
    unsigned char out[E200_SSH_OUT_MAX];
    size_t out_len;
    int cols, rows;
    bool resize;

    /* SFTP. */
    queued q[E200_SFTP_QUEUE];
    unsigned next_id;
    void *files[E200_SFTP_HANDLES]; /* the worker's own */

    /* The worker's own, outside the lock: here rather than on its stack. */
    unsigned char send_buf[E200_SSH_OUT_MAX], read_buf[READ_MAX];
};

struct e200_ssh {
    conn *c;
    slot_kind kind;
    unsigned gen;
};

static pthread_mutex_t list_lock = PTHREAD_MUTEX_INITIALIZER;
static conn *conns;

static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = p;
    while (n--) *v++ = 0;
}

static void free_queue(conn *c)
{
    for (int i = 0; i < E200_SFTP_QUEUE; i++) {
        free(c->q[i].data);
        c->q[i].data = NULL;
        c->q[i].used = false;
    }
}

static void release(conn *c)
{
    pthread_mutex_lock(&c->lock);
    bool last = --c->refs == 0;
    pthread_mutex_unlock(&c->lock);
    if (!last) return;
    free_queue(c);
    pthread_mutex_destroy(&c->lock);
    pthread_cond_destroy(&c->wake);
    wipe(c, sizeof *c);
    free(c);
}

/* Under the lock: no handle is left, so the worker should stop. */
static bool unowned(const conn *c)
{
    return !c->slots[SLOT_SHELL].owned && !c->slots[SLOT_SFTP].owned;
}

static bool quitting(conn *c)
{
    pthread_mutex_lock(&c->lock);
    bool q = unowned(c);
    pthread_mutex_unlock(&c->lock);
    return q;
}

static void mark_all(conn *c)
{
    for (int i = 0; i < SLOTS; i++) c->slots[i].changed = true;
}

/* Set the connection's state. */
static void set_state(conn *c, e200_ssh_state st, e200_ssh_error err)
{
    pthread_mutex_lock(&c->lock);
    c->state = st;
    c->error = err;
    mark_all(c);
    pthread_mutex_unlock(&c->lock);
}

/* Ask whether to trust the host key. Returns true if trusted. */
static bool ask_host(conn *c, const char *type, const char *fp)
{
    pthread_mutex_lock(&c->lock);
    snprintf(c->host_type, sizeof c->host_type, "%s", type);
    snprintf(c->host_fp, sizeof c->host_fp, "%s", fp);
    c->host_answer = 0;
    c->state = E200_SSH_ASK_HOST;
    mark_all(c);
    while (!unowned(c) && c->host_answer == 0) pthread_cond_wait(&c->wake, &c->lock);
    bool trust = !unowned(c) && c->host_answer > 0;
    c->state = E200_SSH_CONNECTING;
    mark_all(c);
    pthread_mutex_unlock(&c->lock);
    return trust;
}

/* Ask for a password or passphrase into out. Returns false if none is given. */
static bool ask_secret(conn *c, e200_ssh_state st, char *out, size_t cap)
{
    pthread_mutex_lock(&c->lock);
    c->secret_answer = 0;
    c->state = st;
    mark_all(c);
    while (!unowned(c) && c->secret_answer == 0) pthread_cond_wait(&c->wake, &c->lock);
    bool given = !unowned(c) && c->secret_answer > 0;
    if (given) snprintf(out, cap, "%s", c->secret);
    wipe(c->secret, sizeof c->secret);
    c->state = E200_SSH_CONNECTING;
    mark_all(c);
    pthread_mutex_unlock(&c->lock);
    return given;
}

static bool has_method(const char *methods, const char *name)
{
    size_t n = strlen(name);
    for (const char *p = methods; (p = strstr(p, name)) != NULL; p += n)
        if ((p == methods || p[-1] == ',') && (p[n] == ',' || p[n] == '\0')) return true;
    return false;
}

/* Log in. Returns E200_SSH_OK, or the error to fail with. */
static e200_ssh_error login(conn *c, void *session)
{
    const e200_ssh_ops *ops = c->ops;
    const char *user = c->target.user;
    char methods[256] = "";
    bool done = false;
    if (!ops->auth_methods(session, user, methods, sizeof methods, &done, STEP_TIMEOUT_MS))
        return E200_SSH_ERR_HANDSHAKE;
    if (done) return E200_SSH_OK;

    char secret[E200_SSH_SECRET_MAX];
    if (c->key_file[0] && has_method(methods, "publickey")) {
        e200_ssh_auth r = ops->auth_key(session, user, c->key_file, "", STEP_TIMEOUT_MS);
        for (int i = 0; r == E200_SSH_AUTH_PASSPHRASE && i < LOGIN_TRIES; i++) {
            if (!ask_secret(c, E200_SSH_ASK_PASSPHRASE, secret, sizeof secret)) break;
            r = ops->auth_key(session, user, c->key_file, secret, STEP_TIMEOUT_MS);
            wipe(secret, sizeof secret);
        }
        if (r == E200_SSH_AUTH_OK) return E200_SSH_OK;
        if (quitting(c)) return E200_SSH_ERR_CANCELLED;
    }
    if (has_method(methods, "password") || has_method(methods, "keyboard-interactive")) {
        for (int i = 0; i < LOGIN_TRIES; i++) {
            if (!ask_secret(c, E200_SSH_ASK_PASSWORD, secret, sizeof secret)) break;
            e200_ssh_auth r = ops->auth_password(session, user, secret, STEP_TIMEOUT_MS);
            wipe(secret, sizeof secret);
            if (r == E200_SSH_AUTH_OK) return E200_SSH_OK;
            if (r == E200_SSH_AUTH_ERROR) break;
        }
    }
    return quitting(c) ? E200_SSH_ERR_CANCELLED : E200_SSH_ERR_AUTH;
}

/* Wait up to ms, or until a handle wakes the worker. */
static void sleep_ms(conn *c, int ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += (long)ms * 1000000L;
    ts.tv_sec += ts.tv_nsec / 1000000000L;
    ts.tv_nsec %= 1000000000L;
    pthread_mutex_lock(&c->lock);
    if (!unowned(c)) pthread_cond_timedwait(&c->wake, &c->lock, &ts);
    pthread_mutex_unlock(&c->lock);
}

/* ---- The shell, on the worker -------------------------------------------- */

/* Close a shell whose owner has gone, and open one for a new owner.
 * Returns false once no handle is left. */
static bool keep_shell(conn *c, void *session)
{
    const e200_ssh_ops *ops = c->ops;
    slot *sh = &c->slots[SLOT_SHELL];
    pthread_mutex_lock(&c->lock);
    if (unowned(c)) {
        pthread_mutex_unlock(&c->lock);
        return false;
    }
    bool close_it = sh->opened && (!sh->owned || sh->gen != sh->opened_gen);
    pthread_mutex_unlock(&c->lock);
    if (close_it) {
        ops->close_shell(session, STEP_TIMEOUT_MS);
        pthread_mutex_lock(&c->lock);
        sh->opened = false;
        pthread_mutex_unlock(&c->lock);
    }

    pthread_mutex_lock(&c->lock);
    bool open_it = !sh->opened && sh->owned && sh->status == CH_PENDING;
    unsigned gen = sh->gen;
    int cols = c->cols, rows = c->rows;
    if (open_it) c->resize = false; /* opened at this size */
    pthread_mutex_unlock(&c->lock);
    if (!open_it) return true;
    bool ok = ops->open_shell(session, E200_SSH_TERM, cols, rows, STEP_TIMEOUT_MS);
    pthread_mutex_lock(&c->lock);
    sh->opened = ok;
    sh->opened_gen = gen;
    if (sh->gen == gen) {
        sh->status = ok ? CH_OPEN : CH_FAILED;
        sh->error = ok ? E200_SSH_OK : E200_SSH_ERR_SHELL;
        sh->changed = true;
    }
    pthread_mutex_unlock(&c->lock);
    return true;
}

/* Move the shell's bytes both ways once, waiting at most wait_ms for the
 * server. With no shell open, wait for a handle instead. Returns false if
 * the session broke. */
static bool pump_shell(conn *c, void *session, int wait_ms)
{
    const e200_ssh_ops *ops = c->ops;
    slot *sh = &c->slots[SLOT_SHELL];
    pthread_mutex_lock(&c->lock);
    bool live = sh->opened && sh->owned && sh->gen == sh->opened_gen && sh->status == CH_OPEN;
    if (!live) {
        pthread_mutex_unlock(&c->lock);
        if (wait_ms > 0) sleep_ms(c, wait_ms);
        return true;
    }
    unsigned gen = sh->gen;
    size_t n_out = c->out_len;
    memcpy(c->send_buf, c->out, n_out);
    c->out_len = 0;
    bool resize = c->resize;
    int cols = c->cols, rows = c->rows;
    c->resize = false;
    size_t room = IN_MAX - c->in_len;
    pthread_mutex_unlock(&c->lock);

    if (n_out && !ops->write(session, c->send_buf, n_out, STEP_TIMEOUT_MS)) return false;
    if (resize) ops->resize(session, cols, rows, STEP_TIMEOUT_MS);
    if (room == 0) {
        /* The owner has not taken what came: wait for it to. */
        if (wait_ms > 0) sleep_ms(c, wait_ms);
        return true;
    }
    int r = ops->read(session, c->read_buf, room < READ_MAX ? room : READ_MAX, wait_ms);
    if (r == -2) return false;
    if (r == -1) {
        /* The shell ended; the connection goes on for SFTP. */
        ops->close_shell(session, STEP_TIMEOUT_MS);
        pthread_mutex_lock(&c->lock);
        sh->opened = false;
        if (sh->gen == gen) {
            sh->status = CH_CLOSED;
            sh->changed = true;
        }
        pthread_mutex_unlock(&c->lock);
        return true;
    }
    if (r > 0) {
        pthread_mutex_lock(&c->lock);
        if (sh->gen == gen && sh->owned) {
            memcpy(c->in + c->in_len, c->read_buf, (size_t)r);
            c->in_len += (size_t)r;
            sh->changed = true;
        }
        pthread_mutex_unlock(&c->lock);
    }
    return true;
}

/* ---- SFTP, on the worker ------------------------------------------------- */

/* Close the files a former owner left open, or (session NULL) forget
 * them when the channel is gone. */
static void forget_files(conn *c, void *session)
{
    for (int i = 0; i < E200_SFTP_HANDLES; i++) {
        if (c->files[i] && session) c->ops->sftp_close(session, c->files[i], STEP_TIMEOUT_MS);
        c->files[i] = NULL;
    }
}

/* Under the lock: answer every request of the current owner still
 * waiting with LOST, and drop those of former owners. */
static void fail_queue(conn *c, unsigned gen)
{
    for (int i = 0; i < E200_SFTP_QUEUE; i++) {
        queued *q = &c->q[i];
        if (!q->used || q->busy) continue;
        if (q->gen != gen) {
            free(q->data);
            q->data = NULL;
            q->used = false;
        } else if (!q->done) {
            q->req.err = E200_FS_LOST;
            q->done = true;
        }
    }
}

/* Close SFTP for an owner that has gone, start it for a new one. */
static void keep_sftp(conn *c, void *session)
{
    const e200_ssh_ops *ops = c->ops;
    slot *sf = &c->slots[SLOT_SFTP];
    pthread_mutex_lock(&c->lock);
    bool stale = sf->opened && (!sf->owned || sf->gen != sf->opened_gen);
    bool stop = stale && !sf->owned;
    /* Requests of a former owner are dropped. */
    for (int i = 0; i < E200_SFTP_QUEUE; i++) {
        queued *q = &c->q[i];
        if (q->used && !q->busy && (!sf->owned || q->gen != sf->gen)) {
            free(q->data);
            q->data = NULL;
            q->used = false;
        }
    }
    pthread_mutex_unlock(&c->lock);
    if (stale) {
        forget_files(c, session);
        if (stop) ops->sftp_stop(session, STEP_TIMEOUT_MS);
        pthread_mutex_lock(&c->lock);
        if (stop) {
            sf->opened = false;
        } else {
            /* The channel stays for the new owner. */
            sf->opened_gen = sf->gen;
            sf->status = CH_OPEN;
            sf->changed = true;
        }
        pthread_mutex_unlock(&c->lock);
    }

    pthread_mutex_lock(&c->lock);
    bool start = !sf->opened && sf->owned && sf->status == CH_PENDING;
    unsigned gen = sf->gen;
    pthread_mutex_unlock(&c->lock);
    if (!start) return;
    bool ok = ops->sftp_start(session, STEP_TIMEOUT_MS);
    pthread_mutex_lock(&c->lock);
    sf->opened = ok;
    sf->opened_gen = gen;
    if (sf->gen == gen) {
        sf->status = ok ? CH_OPEN : CH_FAILED;
        sf->error = ok ? E200_SSH_OK : E200_SSH_ERR_SFTP;
        sf->changed = true;
        if (!ok) fail_queue(c, gen);
    }
    pthread_mutex_unlock(&c->lock);
}

static bool dot_name(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

/* The file or directory behind a request's handle, or NULL. */
static void *file_of(conn *c, int handle)
{
    return handle >= 1 && handle <= E200_SFTP_HANDLES ? c->files[handle - 1] : NULL;
}

static e200_fs_err open_handle(conn *c, void *session, e200_sftp_req *r)
{
    const e200_ssh_ops *ops = c->ops;
    int free_at = -1;
    for (int i = 0; i < E200_SFTP_HANDLES && free_at < 0; i++)
        if (!c->files[i]) free_at = i;
    if (free_at < 0) return E200_FS_NO_MEMORY;
    e200_fs_err err = E200_FS_IO;
    void *h = r->op == E200_SFTP_OPENDIR
                  ? ops->sftp_opendir(session, r->path, &err, STEP_TIMEOUT_MS)
                  : ops->sftp_open(session, r->path, r->op == E200_SFTP_OPEN_WRITE, &err,
                                   STEP_TIMEOUT_MS);
    if (!h) return err == E200_FS_OK ? E200_FS_IO : err;
    c->files[free_at] = h;
    r->handle = free_at + 1;
    return E200_FS_OK;
}

/* What is at path, links not followed. */
static e200_fs_err look(conn *c, void *session, const char *path, e200_fs_info *info)
{
    return c->ops->sftp_stat(session, path, false, info, STEP_TIMEOUT_MS);
}

/* READDIR_MANY: entries packed into data until it might not hold one
 * more, links followed. */
static e200_fs_err read_many(conn *c, void *session, e200_sftp_req *r, void *data)
{
    const e200_ssh_ops *ops = c->ops;
    void *dir = file_of(c, r->handle);
    if (!dir) return E200_FS_IO;
    unsigned char *out = data;
    size_t used = 0;
    e200_fs_err err = E200_FS_OK;
    char name[E200_SFTP_PATH_MAX], full[2 * E200_SFTP_PATH_MAX];
    while (err == E200_FS_OK && used + sizeof(e200_sftp_dirent) + sizeof name <= r->len) {
        e200_sftp_dirent d;
        memset(&d, 0, sizeof d);
        name[0] = '\0';
        bool end = false;
        err = ops->sftp_readdir(session, dir, name, sizeof name, &d.info, &end, STEP_TIMEOUT_MS);
        if (err != E200_FS_OK) break;
        if (end) {
            r->end = true;
            break;
        }
        if (dot_name(name)) continue;
        if (d.info.kind == E200_FS_LINK) {
            size_t dl = strlen(r->path);
            snprintf(full, sizeof full, "%s%s%s", r->path, dl && r->path[dl - 1] == '/' ? "" : "/",
                     name);
            e200_fs_info to;
            memset(&to, 0, sizeof to);
            e200_fs_err e = ops->sftp_stat(session, full, true, &to, STEP_TIMEOUT_MS);
            if (e == E200_FS_LOST) return e;
            if (e == E200_FS_OK) d.info = to;
            d.info.link = true;
        }
        size_t n = strlen(name);
        d.name_len = (uint16_t)n;
        memcpy(out + used, &d, sizeof d);
        memcpy(out + used + sizeof d, name, n);
        used += sizeof d + n;
    }
    r->len = err == E200_FS_OK ? used : 0;
    return err;
}

const char *e200_sftp_dirent_next(const void *data, size_t len, size_t *pos,
                                  e200_sftp_dirent *out)
{
    const unsigned char *b = data;
    if (!b || *pos + sizeof *out > len) return NULL;
    memcpy(out, b + *pos, sizeof *out);
    if (*pos + sizeof *out + out->name_len > len) return NULL;
    const char *name = (const char *)b + *pos + sizeof *out;
    *pos += sizeof *out + out->name_len;
    return name;
}

/* Carry out one request. The answer goes into r (and data). */
static void do_request(conn *c, void *session, e200_sftp_req *r, void *data)
{
    const e200_ssh_ops *ops = c->ops;
    e200_fs_info info;
    e200_fs_err err = E200_FS_IO;
    r->end = false;
    switch (r->op) {
    case E200_SFTP_STAT:
    case E200_SFTP_LSTAT:
        memset(&r->info, 0, sizeof r->info);
        err = ops->sftp_stat(session, r->path, r->op == E200_SFTP_STAT, &r->info, STEP_TIMEOUT_MS);
        break;
    case E200_SFTP_STAT_LINK:
        memset(&r->info, 0, sizeof r->info);
        err = ops->sftp_stat(session, r->path, false, &r->info, STEP_TIMEOUT_MS);
        if (err == E200_FS_OK && r->info.kind == E200_FS_LINK) {
            e200_fs_info to;
            memset(&to, 0, sizeof to);
            e200_fs_err e = ops->sftp_stat(session, r->path, true, &to, STEP_TIMEOUT_MS);
            if (e == E200_FS_LOST) err = e;
            else if (e == E200_FS_OK) r->info = to;
            r->info.link = true;
        }
        break;
    case E200_SFTP_REALPATH:
        r->name[0] = '\0';
        err = ops->sftp_realpath(session, r->path, r->name, sizeof r->name, STEP_TIMEOUT_MS);
        break;
    case E200_SFTP_OPENDIR:
    case E200_SFTP_OPEN_READ:
    case E200_SFTP_OPEN_WRITE: err = open_handle(c, session, r); break;
    case E200_SFTP_READDIR: {
        void *dir = file_of(c, r->handle);
        if (!dir) break;
        do {
            r->name[0] = '\0';
            memset(&r->info, 0, sizeof r->info);
            err = ops->sftp_readdir(session, dir, r->name, sizeof r->name, &r->info, &r->end,
                                    STEP_TIMEOUT_MS);
        } while (err == E200_FS_OK && !r->end && dot_name(r->name));
        break;
    }
    case E200_SFTP_READDIR_MANY: err = read_many(c, session, r, data); break;
    case E200_SFTP_READ: {
        void *f = file_of(c, r->handle);
        if (!f) break;
        size_t got = 0;
        err = ops->sftp_read(session, f, data, r->len, &got, STEP_TIMEOUT_MS);
        r->len = err == E200_FS_OK ? got : 0;
        r->end = err == E200_FS_OK && got == 0;
        break;
    }
    case E200_SFTP_WRITE: {
        void *f = file_of(c, r->handle);
        if (f) err = ops->sftp_write(session, f, data, r->len, STEP_TIMEOUT_MS);
        break;
    }
    case E200_SFTP_CLOSE: {
        void *f = file_of(c, r->handle);
        if (!f) break;
        c->files[r->handle - 1] = NULL;
        err = ops->sftp_close(session, f, STEP_TIMEOUT_MS);
        break;
    }
    case E200_SFTP_SET_MTIME:
        err = ops->sftp_set_mtime(session, r->path, r->mtime, STEP_TIMEOUT_MS);
        break;
    case E200_SFTP_RENAME:
    case E200_SFTP_REPLACE:
        err = ops->sftp_rename(session, r->path, r->path2, r->op == E200_SFTP_REPLACE,
                               STEP_TIMEOUT_MS);
        /* OpenSSH refuses an existing target as a plain failure. */
        if (err == E200_FS_IO && r->op == E200_SFTP_RENAME) {
            e200_fs_err e = look(c, session, r->path2, &info);
            if (e == E200_FS_OK) err = E200_FS_EXISTS;
            else if (e == E200_FS_LOST) err = e;
        }
        break;
    case E200_SFTP_REMOVE: err = ops->sftp_remove(session, r->path, STEP_TIMEOUT_MS); break;
    case E200_SFTP_MKDIR:
        err = ops->sftp_mkdir(session, r->path, STEP_TIMEOUT_MS);
        if (err == E200_FS_IO) {
            e200_fs_err e = look(c, session, r->path, &info);
            if (e == E200_FS_OK) err = E200_FS_EXISTS;
            else if (e == E200_FS_LOST) err = e;
        }
        break;
    case E200_SFTP_RMDIR:
        err = ops->sftp_rmdir(session, r->path, STEP_TIMEOUT_MS);
        if (err == E200_FS_IO) {
            e200_fs_err e = look(c, session, r->path, &info);
            if (e == E200_FS_OK && info.kind == E200_FS_DIR) err = E200_FS_NOT_EMPTY;
            else if (e == E200_FS_LOST) err = e;
        }
        break;
    }
    r->err = err;
}

/* Carry out the oldest request waiting. Returns true if one was done. */
static bool serve_sftp(conn *c, void *session)
{
    slot *sf = &c->slots[SLOT_SFTP];
    pthread_mutex_lock(&c->lock);
    queued *job = NULL;
    if (sf->opened && sf->owned && sf->gen == sf->opened_gen && sf->status == CH_OPEN)
        for (int i = 0; i < E200_SFTP_QUEUE; i++) {
            queued *q = &c->q[i];
            if (q->used && !q->done && !q->busy && q->gen == sf->gen &&
                (!job || q->id - job->id > (1u << 31))) /* the oldest, wrapping */
                job = q;
        }
    if (job) job->busy = true;
    pthread_mutex_unlock(&c->lock);
    if (!job) return false;

    /* Busy: no one else touches the entry until it is done. */
    do_request(c, session, &job->req, job->data);
    bool lost = job->req.err == E200_FS_LOST;
    if (lost) {
        /* The channel is in no state to be used: forget its files and stop it. */
        forget_files(c, NULL);
        c->ops->sftp_stop(session, LOST_STOP_MS);
    }

    pthread_mutex_lock(&c->lock);
    job->busy = false;
    job->done = true;
    if (job->gen == sf->gen) sf->changed = true;
    if (lost) {
        sf->opened = false;
        if (sf->gen == job->gen) {
            sf->status = CH_FAILED;
            sf->error = E200_SSH_ERR_BROKEN;
        }
        fail_queue(c, sf->gen);
    }
    pthread_mutex_unlock(&c->lock);
    return true;
}

/* Under the lock: requests waiting for the worker. */
static bool sftp_waiting(const conn *c)
{
    const slot *sf = &c->slots[SLOT_SFTP];
    if (!sf->opened || sf->status != CH_OPEN) return false;
    for (int i = 0; i < E200_SFTP_QUEUE; i++)
        if (c->q[i].used && !c->q[i].done && c->q[i].gen == sf->gen) return true;
    return false;
}

/* ---- The worker ---------------------------------------------------------- */

/* Serve the shell and SFTP until no handle is left or the session breaks.
 * Returns false if it broke. */
static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void tell_busy(conn *c, void *session, bool *held, bool busy)
{
    if (busy == *held) return;
    *held = busy;
    if (c->ops->sftp_busy) c->ops->sftp_busy(session, busy);
}

static bool serve(conn *c, void *session)
{
    long long last_job = 0;
    bool held = false;
    for (;;) {
        if (!keep_shell(c, session)) break;
        keep_sftp(c, session);
        if (serve_sftp(c, session)) last_job = mono_ms();
        pthread_mutex_lock(&c->lock);
        bool more = sftp_waiting(c);
        pthread_mutex_unlock(&c->lock);
        long long since = mono_ms() - last_job;
        tell_busy(c, session, &held, more || since < SFTP_HOLD_MS);
        /* While files are moving, the next request is likely on its way:
         * look at the shell only briefly, so as not to keep it waiting. */
        int wait = more ? 0 : since < SFTP_BUSY_MS ? 1 : POLL_MS;
        if (!pump_shell(c, session, wait)) {
            tell_busy(c, session, &held, false);
            return false;
        }
    }
    tell_busy(c, session, &held, false);
    return true;
}

static void run(conn *c)
{
    const e200_ssh_ops *ops = c->ops;
    if (!ops) {
        set_state(c, E200_SSH_FAILED, E200_SSH_ERR_NO_SSH);
        return;
    }
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int fd = -1;
    for (;;) {
        fd = e200_net_connect_tcp(c->target.host, c->target.port, CONNECT_TIMEOUT_MS);
        if (fd >= 0 || quitting(c)) break;
        clock_gettime(CLOCK_MONOTONIC, &t);
        if ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000 >=
            E200_SSH_CONNECT_RETRY_MS)
            break;
        sleep_ms(c, CONNECT_PAUSE_MS);
    }
    if (fd < 0) {
        set_state(c, E200_SSH_FAILED, quitting(c) ? E200_SSH_ERR_CANCELLED : E200_SSH_ERR_CONNECT);
        return;
    }
    void *session = quitting(c) ? NULL : ops->start(fd, STEP_TIMEOUT_MS);
    if (!session) {
        close(fd);
        set_state(c, E200_SSH_FAILED, quitting(c) ? E200_SSH_ERR_CANCELLED : E200_SSH_ERR_HANDSHAKE);
        return;
    }

    e200_ssh_error err = E200_SSH_OK;
    char type[E200_SSH_TYPE_MAX], fp[E200_SSH_FP_MAX], hp[E200_SSH_HOST_MAX + 12];
    host_port(&c->target, hp, sizeof hp);
    const char *known = c->has_known_hosts ? c->known_hosts : NULL;
    if (!ops->host_key(session, type, sizeof type, fp, sizeof fp)) {
        err = E200_SSH_ERR_HANDSHAKE;
        goto done;
    }
    switch (e200_known_hosts_check(known, hp, type, fp)) {
    case E200_HOST_KNOWN: break;
    case E200_HOST_CHANGED: err = E200_SSH_ERR_HOST_CHANGED; goto done;
    case E200_HOST_UNKNOWN:
        if (!ask_host(c, type, fp)) {
            err = quitting(c) ? E200_SSH_ERR_CANCELLED : E200_SSH_ERR_HOST_REFUSED;
            goto done;
        }
        e200_known_hosts_add(known, hp, type, fp);
        break;
    }

    err = login(c, session);
    if (err != E200_SSH_OK) goto done;
    set_state(c, E200_SSH_OPEN, E200_SSH_OK);
    err = serve(c, session) ? E200_SSH_ERR_CANCELLED : E200_SSH_ERR_BROKEN;

done:
    forget_files(c, NULL);
    ops->stop(session);
    close(fd);
    set_state(c, E200_SSH_FAILED, err);
}

/* Take the connection out of the list, so that no one joins it. */
static void unlist(conn *c)
{
    pthread_mutex_lock(&list_lock);
    for (conn **p = &conns; *p; p = &(*p)->next)
        if (*p == c) {
            *p = c->next;
            break;
        }
    pthread_mutex_lock(&c->lock);
    c->ended = true;
    pthread_mutex_unlock(&c->lock);
    pthread_mutex_unlock(&list_lock);
}

static void *worker(void *arg)
{
    conn *c = arg;
    run(c);
    unlist(c);
    release(c);
    return NULL;
}

/* ---- Handles ------------------------------------------------------------- */

static bool same_target(const e200_ssh_target *a, const e200_ssh_target *b)
{
    return strcmp(a->user, b->user) == 0 && strcmp(a->host, b->host) == 0 &&
           strcmp(a->port, b->port) == 0;
}

/* Under the connection's lock: make h the owner of the slot. */
static void take_slot(conn *c, e200_ssh *h, slot_kind kind, int cols, int rows)
{
    slot *sl = &c->slots[kind];
    sl->owned = true;
    sl->gen++;
    sl->status = CH_PENDING;
    sl->error = E200_SSH_OK;
    sl->changed = true;
    if (kind == SLOT_SHELL) {
        c->in_len = c->out_len = 0;
        c->cols = cols;
        c->rows = rows;
        c->resize = false;
    }
    h->c = c;
    h->kind = kind;
    h->gen = sl->gen;
}

static e200_ssh *attach(const e200_ssh_ops *ops, const e200_ssh_target *target,
                        const char *key_file, const char *known_hosts, slot_kind kind, int cols,
                        int rows)
{
    if (!target) return NULL;
    e200_ssh *h = calloc(1, sizeof *h);
    if (!h) return NULL;

    pthread_mutex_lock(&list_lock);
    for (conn *c = ops ? conns : NULL; c; c = c->next) {
        if (c->ops != ops || !same_target(&c->target, target)) continue;
        pthread_mutex_lock(&c->lock);
        /* A connection with no handle left is ending; one that failed is
         * of no use. */
        bool can = !c->ended && !unowned(c) && c->state != E200_SSH_FAILED && !c->slots[kind].owned;
        if (can) {
            take_slot(c, h, kind, cols, rows);
            c->refs++;
            pthread_cond_broadcast(&c->wake);
        }
        pthread_mutex_unlock(&c->lock);
        if (can) {
            pthread_mutex_unlock(&list_lock);
            return h;
        }
    }

    conn *c = calloc(1, sizeof *c);
    if (!c) {
        pthread_mutex_unlock(&list_lock);
        free(h);
        return NULL;
    }
    c->ops = ops;
    c->target = *target;
    if (key_file) snprintf(c->key_file, sizeof c->key_file, "%s", key_file);
    if (known_hosts) {
        snprintf(c->known_hosts, sizeof c->known_hosts, "%s", known_hosts);
        c->has_known_hosts = true;
    }
    c->state = E200_SSH_CONNECTING;
    c->refs = 2;
    pthread_mutex_init(&c->lock, NULL);
    pthread_cond_init(&c->wake, NULL);
    take_slot(c, h, kind, cols, rows);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (E200_SSH_STACK > 0) pthread_attr_setstacksize(&attr, E200_SSH_STACK);
    pthread_t thread;
    int rc = pthread_create(&thread, &attr, worker, c);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_unlock(&list_lock);
        c->refs = 1;
        release(c);
        free(h);
        return NULL;
    }
    pthread_detach(thread);
    if (ops) {
        c->next = conns;
        conns = c;
    }
    pthread_mutex_unlock(&list_lock);
    return h;
}

e200_ssh *e200_ssh_new(const e200_ssh_ops *ops, const e200_ssh_target *target,
                       const char *key_file, const char *known_hosts, int cols, int rows)
{
    return attach(ops, target, key_file, known_hosts, SLOT_SHELL, cols, rows);
}

e200_ssh *e200_ssh_new_sftp(const e200_ssh_ops *ops, const e200_ssh_target *target,
                            const char *key_file, const char *known_hosts)
{
    return attach(ops, target, key_file, known_hosts, SLOT_SFTP, 0, 0);
}

void e200_ssh_free(e200_ssh *h)
{
    if (!h) return;
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    slot *sl = &c->slots[h->kind];
    if (sl->gen == h->gen) {
        sl->owned = false;
        if (h->kind == SLOT_SHELL) c->in_len = c->out_len = 0;
    }
    pthread_cond_broadcast(&c->wake);
    pthread_mutex_unlock(&c->lock);
    release(c);
    free(h);
}

bool e200_ssh_same_connection(const e200_ssh *a, const e200_ssh *b)
{
    return a && b && a->c == b->c;
}

e200_ssh_state e200_ssh_poll(e200_ssh *h, e200_ssh_error *err)
{
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    e200_ssh_state st = c->state;
    e200_ssh_error e = c->error;
    if (st == E200_SSH_OPEN) {
        const slot *sl = &c->slots[h->kind];
        switch (sl->status) {
        case CH_PENDING: st = E200_SSH_CONNECTING; break;
        case CH_OPEN: st = E200_SSH_OPEN; break;
        case CH_CLOSED: st = E200_SSH_CLOSED; break;
        case CH_FAILED: st = E200_SSH_FAILED; break;
        }
        e = sl->error;
    }
    if (err) *err = e;
    pthread_mutex_unlock(&c->lock);
    return st;
}

bool e200_ssh_take_change(e200_ssh *h)
{
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    slot *sl = &c->slots[h->kind];
    bool changed = sl->changed;
    sl->changed = false;
    pthread_mutex_unlock(&c->lock);
    return changed;
}

void e200_ssh_host_key(e200_ssh *h, char type[E200_SSH_TYPE_MAX], char fp[E200_SSH_FP_MAX])
{
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    memcpy(type, c->host_type, E200_SSH_TYPE_MAX);
    memcpy(fp, c->host_fp, E200_SSH_FP_MAX);
    pthread_mutex_unlock(&c->lock);
}

void e200_ssh_answer_host(e200_ssh *h, bool trust)
{
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    if (c->state == E200_SSH_ASK_HOST) {
        c->host_answer = trust ? 1 : -1;
        pthread_cond_broadcast(&c->wake);
    }
    pthread_mutex_unlock(&c->lock);
}

void e200_ssh_answer_secret(e200_ssh *h, const char *secret)
{
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    if (c->state == E200_SSH_ASK_PASSWORD || c->state == E200_SSH_ASK_PASSPHRASE) {
        if (secret) {
            snprintf(c->secret, sizeof c->secret, "%s", secret);
            c->secret_answer = 1;
        } else {
            c->secret_answer = -1;
        }
        pthread_cond_broadcast(&c->wake);
    }
    pthread_mutex_unlock(&c->lock);
}

size_t e200_ssh_read(e200_ssh *h, void *buf, size_t cap)
{
    if (h->kind != SLOT_SHELL) return 0;
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    size_t n = c->in_len < cap ? c->in_len : cap;
    memcpy(buf, c->in, n);
    memmove(c->in, c->in + n, c->in_len - n);
    c->in_len -= n;
    pthread_mutex_unlock(&c->lock);
    return n;
}

bool e200_ssh_write(e200_ssh *h, const void *data, size_t n)
{
    if (h->kind != SLOT_SHELL) return false;
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    bool ok = c->out_len + n <= sizeof c->out;
    if (ok) {
        memcpy(c->out + c->out_len, data, n);
        c->out_len += n;
    }
    pthread_mutex_unlock(&c->lock);
    return ok;
}

void e200_ssh_resize(e200_ssh *h, int cols, int rows)
{
    if (h->kind != SLOT_SHELL) return;
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    if (cols != c->cols || rows != c->rows) {
        c->cols = cols;
        c->rows = rows;
        c->resize = true;
    }
    pthread_mutex_unlock(&c->lock);
}

/* ---- File requests ------------------------------------------------------- */

static bool fits(const char *s)
{
    return memchr(s, '\0', E200_SFTP_PATH_MAX) != NULL;
}

unsigned e200_ssh_sftp_send(e200_ssh *h, const e200_sftp_req *req, const void *data)
{
    if (h->kind != SLOT_SFTP || !req || !fits(req->path) || !fits(req->path2)) return 0;
    bool moves = req->op == E200_SFTP_READ || req->op == E200_SFTP_WRITE ||
                 req->op == E200_SFTP_READDIR_MANY;
    if (moves && req->len > E200_SFTP_DATA_MAX) return 0;
    if (req->op == E200_SFTP_WRITE && req->len > 0 && !data) return 0;
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    const slot *sl = &c->slots[SLOT_SFTP];
    unsigned id = 0;
    queued *q = NULL;
    if (c->state == E200_SSH_OPEN && sl->status == CH_OPEN && sl->gen == h->gen)
        for (int i = 0; i < E200_SFTP_QUEUE && !q; i++)
            if (!c->q[i].used) q = &c->q[i];
    if (q) {
        void *buf = NULL;
        if (moves && req->len > 0) {
            buf = malloc(req->len);
            if (buf && req->op == E200_SFTP_WRITE) memcpy(buf, data, req->len);
        }
        if (buf || !moves || req->len == 0) {
            if (++c->next_id == 0) c->next_id = 1;
            id = c->next_id;
            *q = (queued){.used = true, .id = id, .gen = h->gen, .req = *req, .data = buf};
            pthread_cond_broadcast(&c->wake);
        }
    }
    pthread_mutex_unlock(&c->lock);
    return id;
}

bool e200_ssh_sftp_take(e200_ssh *h, unsigned id, e200_sftp_req *out, void *data)
{
    if (h->kind != SLOT_SFTP || id == 0) return false;
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    bool got = false;
    for (int i = 0; i < E200_SFTP_QUEUE && !got; i++) {
        queued *q = &c->q[i];
        if (!q->used || q->id != id || q->gen != h->gen || !q->done) continue;
        if (out) *out = q->req;
        if ((q->req.op == E200_SFTP_READ || q->req.op == E200_SFTP_READDIR_MANY) && data &&
            q->data && q->req.err == E200_FS_OK)
            memcpy(data, q->data, q->req.len);
        free(q->data);
        q->data = NULL;
        q->used = false;
        got = true;
    }
    pthread_mutex_unlock(&c->lock);
    return got;
}

bool e200_ssh_sftp_answered(e200_ssh *h, unsigned id)
{
    if (h->kind != SLOT_SFTP || id == 0) return false;
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    bool done = false;
    for (int i = 0; i < E200_SFTP_QUEUE; i++)
        if (c->q[i].used && c->q[i].id == id && c->q[i].gen == h->gen) done = c->q[i].done;
    pthread_mutex_unlock(&c->lock);
    return done;
}

int e200_ssh_sftp_pending(e200_ssh *h)
{
    if (h->kind != SLOT_SFTP) return 0;
    conn *c = h->c;
    pthread_mutex_lock(&c->lock);
    int n = 0;
    for (int i = 0; i < E200_SFTP_QUEUE; i++)
        if (c->q[i].used && c->q[i].gen == h->gen) n++;
    pthread_mutex_unlock(&c->lock);
    return n;
}
