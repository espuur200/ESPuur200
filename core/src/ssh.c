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

/* ---- Worker -------------------------------------------------------------- */

struct e200_ssh {
    const e200_ssh_ops *ops;
    e200_ssh_target target;
    char key_file[E200_SSH_PATH_MAX];
    char known_hosts[E200_SSH_PATH_MAX];
    bool has_known_hosts;

    pthread_mutex_t lock;
    pthread_cond_t wake;
    int refs; /* the owner and the worker */
    bool quit;

    e200_ssh_state state;
    e200_ssh_error error;
    bool changed;

    char host_type[E200_SSH_TYPE_MAX], host_fp[E200_SSH_FP_MAX];
    int host_answer; /* 0 waiting, 1 trusted, -1 refused */
    char secret[E200_SSH_SECRET_MAX];
    int secret_answer; /* 0 waiting, 1 given, -1 none */

    unsigned char in[IN_MAX];
    size_t in_len;
    unsigned char out[E200_SSH_OUT_MAX];
    size_t out_len;
    int cols, rows;
    bool resize;

    /* The worker's own, outside the lock: here rather than on its stack. */
    unsigned char send_buf[E200_SSH_OUT_MAX], read_buf[READ_MAX];
};

static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = p;
    while (n--) *v++ = 0;
}

static void release(e200_ssh *s)
{
    pthread_mutex_lock(&s->lock);
    bool last = --s->refs == 0;
    pthread_mutex_unlock(&s->lock);
    if (!last) return;
    pthread_mutex_destroy(&s->lock);
    pthread_cond_destroy(&s->wake);
    wipe(s, sizeof *s);
    free(s);
}

/* Set the state unless the owner has gone. Returns false if it has. */
static bool set_state(e200_ssh *s, e200_ssh_state st, e200_ssh_error err)
{
    pthread_mutex_lock(&s->lock);
    bool quit = s->quit;
    if (!quit) {
        s->state = st;
        s->error = err;
        s->changed = true;
    }
    pthread_mutex_unlock(&s->lock);
    return !quit;
}

static bool quitting(e200_ssh *s)
{
    pthread_mutex_lock(&s->lock);
    bool q = s->quit;
    pthread_mutex_unlock(&s->lock);
    return q;
}

/* Ask whether to trust the host key. Returns true if trusted. */
static bool ask_host(e200_ssh *s, const char *type, const char *fp)
{
    pthread_mutex_lock(&s->lock);
    snprintf(s->host_type, sizeof s->host_type, "%s", type);
    snprintf(s->host_fp, sizeof s->host_fp, "%s", fp);
    s->host_answer = 0;
    if (!s->quit) {
        s->state = E200_SSH_ASK_HOST;
        s->changed = true;
    }
    while (!s->quit && s->host_answer == 0) pthread_cond_wait(&s->wake, &s->lock);
    bool trust = !s->quit && s->host_answer > 0;
    if (!s->quit) {
        s->state = E200_SSH_CONNECTING;
        s->changed = true;
    }
    pthread_mutex_unlock(&s->lock);
    return trust;
}

/* Ask for a password or passphrase into out. Returns false if none is given. */
static bool ask_secret(e200_ssh *s, e200_ssh_state st, char *out, size_t cap)
{
    pthread_mutex_lock(&s->lock);
    s->secret_answer = 0;
    if (!s->quit) {
        s->state = st;
        s->changed = true;
    }
    while (!s->quit && s->secret_answer == 0) pthread_cond_wait(&s->wake, &s->lock);
    bool given = !s->quit && s->secret_answer > 0;
    if (given) snprintf(out, cap, "%s", s->secret);
    wipe(s->secret, sizeof s->secret);
    if (!s->quit) {
        s->state = E200_SSH_CONNECTING;
        s->changed = true;
    }
    pthread_mutex_unlock(&s->lock);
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
static e200_ssh_error login(e200_ssh *s, void *session)
{
    const e200_ssh_ops *ops = s->ops;
    const char *user = s->target.user;
    char methods[256] = "";
    bool done = false;
    if (!ops->auth_methods(session, user, methods, sizeof methods, &done, STEP_TIMEOUT_MS))
        return E200_SSH_ERR_HANDSHAKE;
    if (done) return E200_SSH_OK;

    char secret[E200_SSH_SECRET_MAX];
    if (s->key_file[0] && has_method(methods, "publickey")) {
        e200_ssh_auth r = ops->auth_key(session, user, s->key_file, "", STEP_TIMEOUT_MS);
        for (int i = 0; r == E200_SSH_AUTH_PASSPHRASE && i < LOGIN_TRIES; i++) {
            if (!ask_secret(s, E200_SSH_ASK_PASSPHRASE, secret, sizeof secret)) break;
            r = ops->auth_key(session, user, s->key_file, secret, STEP_TIMEOUT_MS);
            wipe(secret, sizeof secret);
        }
        if (r == E200_SSH_AUTH_OK) return E200_SSH_OK;
        if (quitting(s)) return E200_SSH_ERR_CANCELLED;
    }
    if (has_method(methods, "password") || has_method(methods, "keyboard-interactive")) {
        for (int i = 0; i < LOGIN_TRIES; i++) {
            if (!ask_secret(s, E200_SSH_ASK_PASSWORD, secret, sizeof secret)) break;
            e200_ssh_auth r = ops->auth_password(session, user, secret, STEP_TIMEOUT_MS);
            wipe(secret, sizeof secret);
            if (r == E200_SSH_AUTH_OK) return E200_SSH_OK;
            if (r == E200_SSH_AUTH_ERROR) break;
        }
    }
    return quitting(s) ? E200_SSH_ERR_CANCELLED : E200_SSH_ERR_AUTH;
}

static void sleep_ms(e200_ssh *s, int ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += (long)ms * 1000000L;
    ts.tv_sec += ts.tv_nsec / 1000000000L;
    ts.tv_nsec %= 1000000000L;
    pthread_mutex_lock(&s->lock);
    if (!s->quit) pthread_cond_timedwait(&s->wake, &s->lock, &ts);
    pthread_mutex_unlock(&s->lock);
}

/* Move bytes both ways until the shell ends or the owner goes. */
static e200_ssh_state pump(e200_ssh *s, void *session, e200_ssh_error *err)
{
    const e200_ssh_ops *ops = s->ops;
    unsigned char *out = s->send_buf, *in = s->read_buf;
    for (;;) {
        pthread_mutex_lock(&s->lock);
        if (s->quit) {
            pthread_mutex_unlock(&s->lock);
            *err = E200_SSH_ERR_CANCELLED;
            return E200_SSH_FAILED;
        }
        size_t n_out = s->out_len;
        memcpy(out, s->out, n_out);
        s->out_len = 0;
        bool resize = s->resize;
        int cols = s->cols, rows = s->rows;
        s->resize = false;
        size_t room = IN_MAX - s->in_len;
        pthread_mutex_unlock(&s->lock);

        if (n_out && !ops->write(session, out, n_out, STEP_TIMEOUT_MS)) {
            *err = E200_SSH_ERR_BROKEN;
            return E200_SSH_FAILED;
        }
        if (resize) ops->resize(session, cols, rows, STEP_TIMEOUT_MS);
        if (room == 0) {
            /* The owner has not taken what came: wait for it to. */
            sleep_ms(s, POLL_MS);
            continue;
        }
        int r = ops->read(session, in, room < READ_MAX ? room : READ_MAX, POLL_MS);
        if (r < 0) {
            *err = E200_SSH_OK;
            return E200_SSH_CLOSED;
        }
        if (r > 0) {
            pthread_mutex_lock(&s->lock);
            memcpy(s->in + s->in_len, in, (size_t)r);
            s->in_len += (size_t)r;
            s->changed = true;
            pthread_mutex_unlock(&s->lock);
        }
    }
}

static void run(e200_ssh *s)
{
    const e200_ssh_ops *ops = s->ops;
    if (!ops) {
        set_state(s, E200_SSH_FAILED, E200_SSH_ERR_NO_SSH);
        return;
    }
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int fd = -1;
    for (;;) {
        fd = e200_net_connect_tcp(s->target.host, s->target.port, CONNECT_TIMEOUT_MS);
        if (fd >= 0 || quitting(s)) break;
        clock_gettime(CLOCK_MONOTONIC, &t);
        if ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000 >=
            E200_SSH_CONNECT_RETRY_MS)
            break;
        sleep_ms(s, CONNECT_PAUSE_MS);
    }
    if (fd < 0) {
        set_state(s, E200_SSH_FAILED, quitting(s) ? E200_SSH_ERR_CANCELLED : E200_SSH_ERR_CONNECT);
        return;
    }
    void *session = quitting(s) ? NULL : ops->start(fd, STEP_TIMEOUT_MS);
    if (!session) {
        close(fd);
        set_state(s, E200_SSH_FAILED, quitting(s) ? E200_SSH_ERR_CANCELLED : E200_SSH_ERR_HANDSHAKE);
        return;
    }

    e200_ssh_state end = E200_SSH_FAILED;
    e200_ssh_error err = E200_SSH_OK;
    char type[E200_SSH_TYPE_MAX], fp[E200_SSH_FP_MAX], hp[E200_SSH_HOST_MAX + 12];
    host_port(&s->target, hp, sizeof hp);
    const char *known = s->has_known_hosts ? s->known_hosts : NULL;
    if (!ops->host_key(session, type, sizeof type, fp, sizeof fp)) {
        err = E200_SSH_ERR_HANDSHAKE;
        goto done;
    }
    switch (e200_known_hosts_check(known, hp, type, fp)) {
    case E200_HOST_KNOWN: break;
    case E200_HOST_CHANGED: err = E200_SSH_ERR_HOST_CHANGED; goto done;
    case E200_HOST_UNKNOWN:
        if (!ask_host(s, type, fp)) {
            err = quitting(s) ? E200_SSH_ERR_CANCELLED : E200_SSH_ERR_HOST_REFUSED;
            goto done;
        }
        e200_known_hosts_add(known, hp, type, fp);
        break;
    }

    err = login(s, session);
    if (err != E200_SSH_OK) goto done;

    pthread_mutex_lock(&s->lock);
    int cols = s->cols, rows = s->rows;
    s->resize = false;
    pthread_mutex_unlock(&s->lock);
    if (!ops->open_shell(session, E200_SSH_TERM, cols, rows, STEP_TIMEOUT_MS)) {
        err = E200_SSH_ERR_SHELL;
        goto done;
    }
    if (!set_state(s, E200_SSH_OPEN, E200_SSH_OK)) goto done;
    end = pump(s, session, &err);

done:
    ops->stop(session);
    close(fd);
    set_state(s, end, err);
}

static void *worker(void *arg)
{
    e200_ssh *s = arg;
    run(s);
    release(s);
    return NULL;
}

e200_ssh *e200_ssh_new(const e200_ssh_ops *ops, const e200_ssh_target *target,
                       const char *key_file, const char *known_hosts, int cols, int rows)
{
    if (!target) return NULL;
    e200_ssh *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->ops = ops;
    s->target = *target;
    if (key_file) snprintf(s->key_file, sizeof s->key_file, "%s", key_file);
    if (known_hosts) {
        snprintf(s->known_hosts, sizeof s->known_hosts, "%s", known_hosts);
        s->has_known_hosts = true;
    }
    s->cols = cols;
    s->rows = rows;
    s->state = E200_SSH_CONNECTING;
    s->refs = 2;
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->wake, NULL);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (E200_SSH_STACK > 0) pthread_attr_setstacksize(&attr, E200_SSH_STACK);
    pthread_t thread;
    int rc = pthread_create(&thread, &attr, worker, s);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        s->refs = 1;
        release(s);
        return NULL;
    }
    pthread_detach(thread);
    return s;
}

void e200_ssh_free(e200_ssh *s)
{
    if (!s) return;
    pthread_mutex_lock(&s->lock);
    s->quit = true;
    pthread_cond_broadcast(&s->wake);
    pthread_mutex_unlock(&s->lock);
    release(s);
}

e200_ssh_state e200_ssh_poll(e200_ssh *s, e200_ssh_error *err)
{
    pthread_mutex_lock(&s->lock);
    e200_ssh_state st = s->state;
    if (err) *err = s->error;
    pthread_mutex_unlock(&s->lock);
    return st;
}

bool e200_ssh_take_change(e200_ssh *s)
{
    pthread_mutex_lock(&s->lock);
    bool c = s->changed;
    s->changed = false;
    pthread_mutex_unlock(&s->lock);
    return c;
}

void e200_ssh_host_key(e200_ssh *s, char type[E200_SSH_TYPE_MAX], char fp[E200_SSH_FP_MAX])
{
    pthread_mutex_lock(&s->lock);
    memcpy(type, s->host_type, E200_SSH_TYPE_MAX);
    memcpy(fp, s->host_fp, E200_SSH_FP_MAX);
    pthread_mutex_unlock(&s->lock);
}

void e200_ssh_answer_host(e200_ssh *s, bool trust)
{
    pthread_mutex_lock(&s->lock);
    if (s->state == E200_SSH_ASK_HOST) {
        s->host_answer = trust ? 1 : -1;
        pthread_cond_broadcast(&s->wake);
    }
    pthread_mutex_unlock(&s->lock);
}

void e200_ssh_answer_secret(e200_ssh *s, const char *secret)
{
    pthread_mutex_lock(&s->lock);
    if (s->state == E200_SSH_ASK_PASSWORD || s->state == E200_SSH_ASK_PASSPHRASE) {
        if (secret) {
            snprintf(s->secret, sizeof s->secret, "%s", secret);
            s->secret_answer = 1;
        } else {
            s->secret_answer = -1;
        }
        pthread_cond_broadcast(&s->wake);
    }
    pthread_mutex_unlock(&s->lock);
}

size_t e200_ssh_read(e200_ssh *s, void *buf, size_t cap)
{
    pthread_mutex_lock(&s->lock);
    size_t n = s->in_len < cap ? s->in_len : cap;
    memcpy(buf, s->in, n);
    memmove(s->in, s->in + n, s->in_len - n);
    s->in_len -= n;
    pthread_mutex_unlock(&s->lock);
    return n;
}

bool e200_ssh_write(e200_ssh *s, const void *data, size_t n)
{
    pthread_mutex_lock(&s->lock);
    bool ok = s->out_len + n <= sizeof s->out;
    if (ok) {
        memcpy(s->out + s->out_len, data, n);
        s->out_len += n;
    }
    pthread_mutex_unlock(&s->lock);
    return ok;
}

void e200_ssh_resize(e200_ssh *s, int cols, int rows)
{
    pthread_mutex_lock(&s->lock);
    if (cols != s->cols || rows != s->rows) {
        s->cols = cols;
        s->rows = rows;
        s->resize = true;
    }
    pthread_mutex_unlock(&s->lock);
}
