/* SSH for the core (e200_ssh_ops), on libssh2 with its mbedTLS backend
 * (third_party/libssh2, CONFIG_ESP200_SSH). The core connects the socket
 * (non-blocking) and calls these from the SSH worker's thread, as the
 * simulator's sim_ssh.c does on the desktop's libssh2: each libssh2 call is
 * retried while it asks to wait for the socket, up to the caller's limit.
 *
 * Differences from the simulator:
 *
 * - The key file is read into memory and given to libssh2 with the public
 *   key beside it (the same name and ".pub"), when there is one. mbedTLS
 *   reads PEM keys but not OpenSSH's own format, so libssh2 cannot work
 *   out the public key of an OpenSSH-format key by itself; it can still
 *   sign with an ECDSA key in that format. RSA keys must be PEM. There is
 *   no Ed25519 with this backend.
 * - libssh2's memory is taken from PSRAM; mbedTLS's goes there anyway
 *   (CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC). The worker's stack stays internal,
 *   since it writes the known-hosts file to flash.
 * - The CPU is held at full speed through the key exchange and the login,
 *   as for a TLS handshake, and Wi-Fi is kept on through short idle while
 *   a session is open (port_power_net_hold).
 *
 * The handshake and the login are logged with their times, the internal
 * heap and the worker's stack margin, and the margin again when the
 * session ends, so that the stack can be sized from measurements. Nothing
 * secret is logged. */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/poll.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <libssh2.h>
#include <libssh2_sftp.h>

#include "e200/hal.h"
#include "port.h"

static const char *TAG = "ssh";

#define KEY_MAX 8192 /* larger than any key file this takes */

#define SFTP_OPEN_MAX 16

typedef struct {
    LIBSSH2_SESSION *s;
    LIBSSH2_CHANNEL *ch;
    LIBSSH2_SFTP *sftp;
    LIBSSH2_SFTP_HANDLE *handles[SFTP_OPEN_MAX];
    int fd;
    char methods[256];    /* as the server listed them */
    const char *password; /* for keyboard-interactive, while it runs */
    bool moving;          /* port_power_transfer held (ssh_sftp_busy) */
} session;

static pthread_once_t once = PTHREAD_ONCE_INIT;
static int init_rc = -1;

static void init(void)
{
    init_rc = libssh2_init(0);
    if (init_rc != 0) ESP_LOGE(TAG, "libssh2_init failed (%d)", init_rc);
}

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void log_point(const char *what, int64_t start)
{
    ESP_LOGI(TAG, "%s %lld ms; internal free %u min %u; stack margin %u", what,
             (long long)(now_ms() - start), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

/* libssh2's allocator: PSRAM first, internal RAM if that is full. */
static void *ps_alloc(size_t n, void **abstract)
{
    (void)abstract;
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(n);
}

static void *ps_realloc(void *ptr, size_t n, void **abstract)
{
    (void)abstract;
    void *p = heap_caps_realloc(ptr, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : realloc(ptr, n);
}

static void ps_free(void *ptr, void **abstract)
{
    (void)abstract;
    free(ptr); /* heap_caps memory is freed by free() too */
}

/* Key exchange and signatures are CPU work that frequency scaling
 * (power.c) would otherwise run at 80 MHz. */
static void hold_full_speed(bool on)
{
#if CONFIG_PM_ENABLE
    static esp_pm_lock_handle_t lock;
    if (!lock && esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "ssh", &lock) != ESP_OK) return;
    if (on)
        esp_pm_lock_acquire(lock);
    else
        esp_pm_lock_release(lock);
#else
    (void)on;
#endif
}

/* After libssh2 said EAGAIN: wait for the socket in the direction it
 * needs. Returns false once the deadline has passed. */
static bool wait_sock(const session *ss, int64_t deadline)
{
    int64_t left = deadline - now_ms();
    if (left <= 0) return false;
    int dir = libssh2_session_block_directions(ss->s);
    short events = 0;
    if (dir & LIBSSH2_SESSION_BLOCK_INBOUND) events |= POLLIN;
    if (dir & LIBSSH2_SESSION_BLOCK_OUTBOUND) events |= POLLOUT;
    if (!events) events = POLLIN;
    struct pollfd p = {ss->fd, events, 0};
    int n;
    do {
        n = poll(&p, 1, (int)left);
    } while (n < 0 && errno == EINTR);
    return n >= 0;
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

/* The SFTP calls are the simulator's, shared. */
#include "../../../sim/ssh_sftp.inc"

static void ssh_sftp_busy(void *ptr, bool busy)
{
    session *ss = ptr;
    if (busy == ss->moving) return;
    ss->moving = busy;
    port_power_transfer(busy);
}

static void ssh_stop(void *ptr)
{
    session *ss = ptr;
    if (!ss) return;
    ssh_sftp_busy(ss, false);
    if (ss->s) {
        ssh_sftp_stop(ss, 1000);
        ssh_close_shell(ss, 1000);
    }
    int64_t deadline = now_ms() + 1000;
    int rc;
    if (ss->s) {
        AGAIN(ss, deadline, rc, libssh2_session_disconnect(ss->s, "bye"));
        AGAIN(ss, deadline, rc, libssh2_session_free(ss->s));
    }
    (void)rc;
    free(ss);
    port_power_net_hold(false);
    ESP_LOGI(TAG, "closed; stack margin %u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

static void *ssh_start(int fd, int timeout_ms)
{
    pthread_once(&once, init);
    if (init_rc != 0) return NULL;
    session *ss = calloc(1, sizeof *ss);
    if (!ss) return NULL;
    port_power_net_hold(true); /* undone by ssh_stop */
    ss->fd = fd;
    ss->s = libssh2_session_init_ex(ps_alloc, ps_free, ps_realloc, ss);
    if (!ss->s) {
        ssh_stop(ss);
        return NULL;
    }
    libssh2_session_set_blocking(ss->s, 0);
    int64_t start = now_ms(), deadline = start + timeout_ms;
    int rc;
    hold_full_speed(true);
    AGAIN(ss, deadline, rc, libssh2_session_handshake(ss->s, fd));
    hold_full_speed(false);
    if (rc != 0) {
        char *msg = NULL;
        libssh2_session_last_error(ss->s, &msg, NULL, 0);
        ESP_LOGW(TAG, "handshake failed after %lld ms (%d: %s)", (long long)(now_ms() - start), rc,
                 msg ? msg : "");
        ssh_stop(ss);
        return NULL;
    }
    log_point("handshake", start);
    const char *kex = libssh2_session_methods(ss->s, LIBSSH2_METHOD_KEX);
    const char *cipher = libssh2_session_methods(ss->s, LIBSSH2_METHOD_CRYPT_CS);
    const char *hostkey = libssh2_session_methods(ss->s, LIBSSH2_METHOD_HOSTKEY);
    ESP_LOGI(TAG, "kex %s, host key %s, cipher %s", kex ? kex : "?", hostkey ? hostkey : "?",
             cipher ? cipher : "?");
    return ss;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void base64(const unsigned char *in, size_t n, char *out, size_t cap)
{
    const char *abc = B64;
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
    int64_t deadline = now_ms() + timeout_ms;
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

/* A whole file, at most KEY_MAX bytes, in PSRAM, or NULL. */
static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *buf = heap_caps_malloc(KEY_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) buf = malloc(KEY_MAX);
    size_t n = buf ? fread(buf, 1, KEY_MAX, f) : 0;
    bool ok = buf && !ferror(f) && n > 0 && n < KEY_MAX;
    fclose(f);
    if (!ok) {
        if (buf) memset(buf, 0, KEY_MAX);
        free(buf);
        return NULL;
    }
    *len = n;
    return buf;
}

/* Whether a private key file is locked with a passphrase: an OpenSSH-format
 * key whose cipher is not "none", or a PEM key marked ENCRYPTED. */
static bool key_encrypted(const char *key, size_t len)
{
    static const char begin[] = "-----BEGIN OPENSSH PRIVATE KEY-----";
    const char *p = memmem(key, len, begin, sizeof begin - 1);
    if (!p) return memmem(key, len, "ENCRYPTED", 9) != NULL;
    p += sizeof begin - 1;
    const char *end = key + len;
    /* The first 48 bytes: "openssh-key-v1\0", then the cipher's name as
     * an SSH string (4-byte length and the name). */
    unsigned char raw[48];
    size_t n = 0;
    unsigned v = 0;
    int bits = 0;
    for (; p < end && n < sizeof raw && *p != '=' && *p != '-'; p++) {
        const char *at = *p ? strchr(B64, *p) : NULL;
        if (!at) continue; /* line breaks */
        v = (v << 6) | (unsigned)(at - B64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            raw[n++] = (unsigned char)(v >> bits);
        }
    }
    static const char magic[] = "openssh-key-v1"; /* with its NUL */
    if (n < sizeof magic + 4 || memcmp(raw, magic, sizeof magic) != 0) return false;
    const unsigned char *q = raw + sizeof magic;
    uint32_t name_len = (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3];
    q += 4;
    if (name_len != 4 || q + 4 > raw + n) return true;
    return memcmp(q, "none", 4) != 0;
}

static void free_secret(char *p)
{
    if (!p) return;
    volatile char *v = p;
    for (size_t i = 0; i < KEY_MAX; i++) v[i] = 0;
    free(p);
}

static e200_ssh_auth ssh_auth_key(void *ptr, const char *user, const char *key_file,
                                  const char *passphrase, int timeout_ms)
{
    session *ss = ptr;
    size_t key_len = 0, pub_len = 0;
    char *key = read_file(key_file, &key_len);
    if (!key) {
        ESP_LOGW(TAG, "cannot read the key file");
        return E200_SSH_AUTH_ERROR;
    }
    bool locked = key_encrypted(key, key_len);
    if (locked && !passphrase[0]) {
        /* Ask first, rather than send a key it cannot sign with. */
        free_secret(key);
        return E200_SSH_AUTH_PASSPHRASE;
    }
    char pub_path[300];
    snprintf(pub_path, sizeof pub_path, "%s.pub", key_file);
    char *pub = read_file(pub_path, &pub_len);

    int64_t start = now_ms(), deadline = start + timeout_ms;
    int rc;
    hold_full_speed(true);
    AGAIN(ss, deadline, rc,
          libssh2_userauth_publickey_frommemory(ss->s, user, strlen(user), pub, pub ? pub_len : 0,
                                                key, key_len, passphrase));
    hold_full_speed(false);
    free_secret(key);
    free(pub);
    if (rc == 0)
        log_point("key login", start);
    else {
        /* libssh2's message tells a passphrase that did not open the key
         * ("Callback returned error") from a signature the server refused. */
        char *msg = NULL;
        libssh2_session_last_error(ss->s, &msg, NULL, 0);
        ESP_LOGI(TAG, "key login failed (%d: %s)%s", rc, msg ? msg : "",
                 pub ? "" : ", no .pub file beside the key");
    }
    /* A key file that is there but cannot be used is taken to be locked.
     * From memory, a locked key that the passphrase does not open fails
     * when libssh2 signs with it, after the server took the public key. */
    if (rc == LIBSSH2_ERROR_FILE) return E200_SSH_AUTH_PASSPHRASE;
    if (locked && rc == LIBSSH2_ERROR_PUBLICKEY_UNVERIFIED) return E200_SSH_AUTH_PASSPHRASE;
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
        size_t n = strlen(pw);
        /* libssh2 frees the answers with the session's allocator. */
        responses[i].text = ps_alloc(n + 1, NULL);
        if (responses[i].text) memcpy(responses[i].text, pw, n + 1);
        responses[i].length = responses[i].text ? (unsigned)n : 0;
    }
}

static e200_ssh_auth ssh_auth_password(void *ptr, const char *user, const char *password,
                                       int timeout_ms)
{
    session *ss = ptr;
    int64_t deadline = now_ms() + timeout_ms;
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
    int64_t deadline = now_ms() + timeout_ms;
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
    if (rc == 0) ESP_LOGI(TAG, "shell open, %dx%d", cols, rows);
    return rc == 0;
}

static int ssh_read(void *ptr, void *buf, size_t cap, int timeout_ms)
{
    session *ss = ptr;
    if (!ss->ch) return -1;
    int64_t deadline = now_ms() + timeout_ms;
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
    int64_t deadline = now_ms() + timeout_ms;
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
    int64_t deadline = now_ms() + timeout_ms;
    int rc;
    AGAIN(ss, deadline, rc, libssh2_channel_request_pty_size(ss->ch, cols, rows));
    return rc == 0;
}

const e200_ssh_ops *e200_hal_ssh(void)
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
        .sftp_busy = ssh_sftp_busy,
    };
    return &ops;
}
