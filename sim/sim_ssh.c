/* SSH for the simulator, on libssh2. Built only when libssh2 is found;
 * without it the terminal cannot connect.
 *
 * libssh2 is used in non-blocking mode, and every call is retried while it
 * asks to wait for the socket, up to the caller's time limit. */
#define _POSIX_C_SOURCE 200809L

#include <libssh2.h>
#include <libssh2_sftp.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "sim.h"

#define SFTP_OPEN_MAX 16

typedef struct {
    LIBSSH2_SESSION *s;
    LIBSSH2_CHANNEL *ch;
    LIBSSH2_SFTP *sftp;
    LIBSSH2_SFTP_HANDLE *handles[SFTP_OPEN_MAX];
    int fd;
    char methods[256];    /* as the server listed them */
    const char *password; /* for keyboard-interactive, while it runs */
} session;

static pthread_once_t once = PTHREAD_ONCE_INIT;
static int init_rc = -1;

static void init(void)
{
    init_rc = libssh2_init(0);
}

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* After libssh2 said EAGAIN: wait for the socket in the direction it
 * needs. Returns false once the deadline has passed. */
static bool wait_sock(const session *ss, long long deadline)
{
    long long left = deadline - now_ms();
    if (left <= 0) return false;
    int dir = libssh2_session_block_directions(ss->s);
    short events = 0;
    if (dir & LIBSSH2_SESSION_BLOCK_INBOUND) events |= POLLIN;
    if (dir & LIBSSH2_SESSION_BLOCK_OUTBOUND) events |= POLLOUT;
    if (!events) events = POLLIN;
    struct pollfd p = {ss->fd, events, 0};
    return poll(&p, 1, (int)left) >= 0;
}

/* Call `expr` until it stops asking to wait, or time runs out. */
#define AGAIN(ss, deadline, rc, expr)                                                   \
    do {                                                                                \
        while (((rc) = (expr)) == LIBSSH2_ERROR_EAGAIN && wait_sock((ss), (deadline))) { \
        }                                                                               \
    } while (0)

static bool would_block(const session *ss)
{
    return libssh2_session_last_errno(ss->s) == LIBSSH2_ERROR_EAGAIN;
}

#include "ssh_sftp.inc"

static void ssh_stop(void *ptr)
{
    session *ss = ptr;
    if (!ss) return;
    if (ss->s) {
        ssh_sftp_stop(ss, 1000);
        ssh_close_shell(ss, 1000);
    }
    long long deadline = now_ms() + 1000;
    int rc;
    if (ss->s) {
        AGAIN(ss, deadline, rc, libssh2_session_disconnect(ss->s, "bye"));
        AGAIN(ss, deadline, rc, libssh2_session_free(ss->s));
    }
    (void)rc;
    free(ss);
}

static void *ssh_start(int fd, int timeout_ms)
{
    pthread_once(&once, init);
    if (init_rc != 0) return NULL;
    session *ss = calloc(1, sizeof *ss);
    if (!ss) return NULL;
    ss->fd = fd;
    ss->s = libssh2_session_init_ex(NULL, NULL, NULL, ss);
    if (!ss->s) {
        free(ss);
        return NULL;
    }
    libssh2_session_set_blocking(ss->s, 0);
    long long deadline = now_ms() + timeout_ms;
    int rc;
    AGAIN(ss, deadline, rc, libssh2_session_handshake(ss->s, fd));
    if (rc != 0) {
        ssh_stop(ss);
        return NULL;
    }
    return ss;
}

static void base64(const unsigned char *in, size_t n, char *out, size_t cap)
{
    static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n && o + 5 < cap; i += 3) {
        unsigned v = (unsigned)in[i] << 16;
        if (i + 1 < n) v |= (unsigned)in[i + 1] << 8;
        if (i + 2 < n) v |= in[i + 2];
        out[o++] = abc[(v >> 18) & 63];
        out[o++] = abc[(v >> 12) & 63];
        if (i + 1 < n) out[o++] = abc[(v >> 6) & 63]; /* unpadded, as OpenSSH prints it */
        if (i + 2 < n) out[o++] = abc[v & 63];
    }
    out[o] = '\0';
}

static bool ssh_host_key(void *ptr, char *type, size_t type_cap, char *fp, size_t fp_cap)
{
    session *ss = ptr;
    const char *hash = libssh2_hostkey_hash(ss->s, LIBSSH2_HOSTKEY_HASH_SHA256);
    size_t len = 0;
    int kind = 0;
    if (!hash || !libssh2_session_hostkey(ss->s, &len, &kind)) return false;
    const char *name;
    switch (kind) {
    case LIBSSH2_HOSTKEY_TYPE_RSA: name = "ssh-rsa"; break;
    case LIBSSH2_HOSTKEY_TYPE_DSS: name = "ssh-dss"; break;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_256: name = "ecdsa-sha2-nistp256"; break;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_384: name = "ecdsa-sha2-nistp384"; break;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_521: name = "ecdsa-sha2-nistp521"; break;
    case LIBSSH2_HOSTKEY_TYPE_ED25519: name = "ssh-ed25519"; break;
    default: name = "unknown"; break;
    }
    snprintf(type, type_cap, "%s", name);
    char b64[64];
    base64((const unsigned char *)hash, 32, b64, sizeof b64);
    snprintf(fp, fp_cap, "SHA256:%s", b64);
    return true;
}

static bool ssh_auth_methods(void *ptr, const char *user, char *out, size_t cap, bool *done,
                             int timeout_ms)
{
    session *ss = ptr;
    long long deadline = now_ms() + timeout_ms;
    char *list;
    while (!(list = libssh2_userauth_list(ss->s, user, (unsigned)strlen(user))) &&
           would_block(ss) && wait_sock(ss, deadline)) {
    }
    *done = false;
    if (!list) {
        if (!libssh2_userauth_authenticated(ss->s)) return false;
        *done = true;
        list = "";
    }
    snprintf(ss->methods, sizeof ss->methods, "%s", list);
    snprintf(out, cap, "%s", list);
    return true;
}

static bool listed(const session *ss, const char *name)
{
    size_t n = strlen(name);
    for (const char *p = ss->methods; (p = strstr(p, name)) != NULL; p += n)
        if ((p == ss->methods || p[-1] == ',') && (p[n] == ',' || p[n] == '\0')) return true;
    return false;
}

static e200_ssh_auth auth_result(int rc)
{
    switch (rc) {
    case 0: return E200_SSH_AUTH_OK;
    case LIBSSH2_ERROR_AUTHENTICATION_FAILED:
    case LIBSSH2_ERROR_PUBLICKEY_UNVERIFIED:
    case LIBSSH2_ERROR_METHOD_NOT_SUPPORTED: return E200_SSH_AUTH_DENIED;
    default: return E200_SSH_AUTH_ERROR;
    }
}

static e200_ssh_auth ssh_auth_key(void *ptr, const char *user, const char *key_file,
                                  const char *passphrase, int timeout_ms)
{
    session *ss = ptr;
    if (access(key_file, R_OK) != 0) return E200_SSH_AUTH_ERROR;
    long long deadline = now_ms() + timeout_ms;
    int rc;
    AGAIN(ss, deadline, rc,
          libssh2_userauth_publickey_fromfile_ex(ss->s, user, (unsigned)strlen(user), NULL,
                                                 key_file, passphrase));
    /* A key file that is there but cannot be read is a locked one. */
    if (rc == LIBSSH2_ERROR_FILE) return E200_SSH_AUTH_PASSPHRASE;
    return auth_result(rc);
}

static void kbd_answer(const char *name, int name_len, const char *instruction,
                       int instruction_len, int num_prompts,
                       const LIBSSH2_USERAUTH_KBDINT_PROMPT *prompts,
                       LIBSSH2_USERAUTH_KBDINT_RESPONSE *responses, void **abstract)
{
    (void)name;
    (void)name_len;
    (void)instruction;
    (void)instruction_len;
    (void)prompts;
    const session *ss = *abstract;
    for (int i = 0; i < num_prompts; i++) {
        const char *pw = ss->password ? ss->password : "";
        responses[i].text = strdup(pw);
        responses[i].length = responses[i].text ? (unsigned)strlen(pw) : 0;
    }
}

static e200_ssh_auth ssh_auth_password(void *ptr, const char *user, const char *password,
                                       int timeout_ms)
{
    session *ss = ptr;
    long long deadline = now_ms() + timeout_ms;
    int rc;
    unsigned ulen = (unsigned)strlen(user);
    if (listed(ss, "password") || !listed(ss, "keyboard-interactive")) {
        AGAIN(ss, deadline, rc,
              libssh2_userauth_password_ex(ss->s, user, ulen, password,
                                           (unsigned)strlen(password), NULL));
        return auth_result(rc);
    }
    ss->password = password;
    AGAIN(ss, deadline, rc,
          libssh2_userauth_keyboard_interactive_ex(ss->s, user, ulen, kbd_answer));
    ss->password = NULL;
    return auth_result(rc);
}

static bool ssh_open_shell(void *ptr, const char *term, int cols, int rows, int timeout_ms)
{
    session *ss = ptr;
    long long deadline = now_ms() + timeout_ms;
    while (!(ss->ch = libssh2_channel_open_session(ss->s)) && would_block(ss) &&
           wait_sock(ss, deadline)) {
    }
    if (!ss->ch) return false;
    int rc;
    AGAIN(ss, deadline, rc,
          libssh2_channel_request_pty_ex(ss->ch, term, (unsigned)strlen(term), NULL, 0, cols,
                                         rows, 0, 0));
    if (rc != 0) return false;
    AGAIN(ss, deadline, rc, libssh2_channel_shell(ss->ch));
    return rc == 0;
}

static int ssh_read(void *ptr, void *buf, size_t cap, int timeout_ms)
{
    session *ss = ptr;
    if (!ss->ch) return -1;
    long long deadline = now_ms() + timeout_ms;
    for (;;) {
        ssize_t n = libssh2_channel_read(ss->ch, buf, cap);
        if (n == LIBSSH2_ERROR_EAGAIN || n == 0) {
            ssize_t e = libssh2_channel_read_stderr(ss->ch, buf, cap);
            if (e > 0) return (int)e;
            if (libssh2_channel_eof(ss->ch)) return -1;
            if (!wait_sock(ss, deadline)) return 0;
            if (now_ms() >= deadline) return 0;
            continue;
        }
        if (n < 0) return libssh2_channel_eof(ss->ch) ? -1 : -2;
        return (int)n;
    }
}

static bool ssh_write(void *ptr, const void *buf, size_t n, int timeout_ms)
{
    session *ss = ptr;
    long long deadline = now_ms() + timeout_ms;
    const char *p = buf;
    while (n > 0) {
        ssize_t w = libssh2_channel_write(ss->ch, p, n);
        if (w == LIBSSH2_ERROR_EAGAIN) {
            if (!wait_sock(ss, deadline) || now_ms() >= deadline) return false;
            continue;
        }
        if (w < 0) return false;
        p += w;
        n -= (size_t)w;
    }
    return true;
}

static bool ssh_resize(void *ptr, int cols, int rows, int timeout_ms)
{
    session *ss = ptr;
    long long deadline = now_ms() + timeout_ms;
    int rc;
    AGAIN(ss, deadline, rc, libssh2_channel_request_pty_size(ss->ch, cols, rows));
    return rc == 0;
}

const e200_ssh_ops *sim_ssh(void)
{
    static const e200_ssh_ops ops = {
        .start = ssh_start,
        .host_key = ssh_host_key,
        .auth_methods = ssh_auth_methods,
        .auth_key = ssh_auth_key,
        .auth_password = ssh_auth_password,
        .open_shell = ssh_open_shell,
        .read = ssh_read,
        .write = ssh_write,
        .resize = ssh_resize,
        .close_shell = ssh_close_shell,
        .stop = ssh_stop,
        .sftp_start = ssh_sftp_start,
        .sftp_stop = ssh_sftp_stop,
        .sftp_stat = ssh_sftp_stat,
        .sftp_realpath = ssh_sftp_realpath,
        .sftp_opendir = ssh_sftp_opendir,
        .sftp_readdir = ssh_sftp_readdir,
        .sftp_open = ssh_sftp_open,
        .sftp_read = ssh_sftp_read,
        .sftp_write = ssh_sftp_write,
        .sftp_close = ssh_sftp_close,
        .sftp_set_mtime = ssh_sftp_set_mtime,
        .sftp_rename = ssh_sftp_rename,
        .sftp_remove = ssh_sftp_remove,
        .sftp_mkdir = ssh_sftp_mkdir,
        .sftp_rmdir = ssh_sftp_rmdir,
    };
    return &ops;
}
