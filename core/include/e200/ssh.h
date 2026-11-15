/* SSH client: one shell session to a remote host, run on a worker thread.
 *
 * The protocol itself comes from the target (e200_ssh_ops in hal.h). This
 * module makes the TCP connection, checks the server's host key against
 * the known-hosts file, logs in with a key file or a password, and moves
 * the shell's bytes through buffers, so the caller never waits on the
 * network: it polls the state, answers questions (a new host key, a
 * password), reads what has arrived and queues what is typed.
 *
 * Known hosts are kept in a file of the device's own, one per line:
 *
 *   host:port key-type SHA256:fingerprint
 *
 * An unknown host is asked about; a host whose key has changed is refused
 * until its line is taken out of the file by hand.
 *
 * This module allocates memory and uses POSIX threads. */
#ifndef E200_SSH_H
#define E200_SSH_H

#include <stdbool.h>
#include <stddef.h>

#include "e200/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_SSH_HOST_MAX 128
#define E200_SSH_USER_MAX 64
#define E200_SSH_PATH_MAX 256
#define E200_SSH_SECRET_MAX 256
#define E200_SSH_FP_MAX 96
#define E200_SSH_TYPE_MAX 32
/* Terminal type given to the remote side. */
#define E200_SSH_TERM "xterm"

typedef struct {
    char user[E200_SSH_USER_MAX];
    char host[E200_SSH_HOST_MAX];
    char port[8];
} e200_ssh_target;

/* Read "user@host", "user@host:port" or "user@[v6 address]:port". The port
 * defaults to 22. Returns false if the user or host is missing, a part
 * does not fit, or the text has blanks or control characters. */
bool e200_ssh_parse_target(const char *text, e200_ssh_target *out);

/* Write a target back as text: user@host, with :port unless it is 22. */
void e200_ssh_target_text(const e200_ssh_target *t, char *out, size_t cap);

/* ---- Host aliases ---------------------------------------------------------
 *
 * Short names for hosts, in a subset of OpenSSH's client config, so that
 * entries can be copied from ~/.ssh/config:
 *
 *   Host work w                # one or more names
 *       HostName work.example.org
 *       User me
 *       Port 2222
 *       IdentityFile ~/keys/work_ed25519
 *
 * Keywords are case-insensitive and may be followed by '=' or blanks.
 * Settings before the first Host line, or under "Host *", apply to every
 * host; as in OpenSSH, the first value found wins. Other patterns, Match
 * blocks and other keywords are skipped, except that a host using
 * ProxyJump or ProxyCommand is marked, because it cannot be reached the way
 * it is meant to be. A leading "~/" in IdentityFile is the HOME folder
 * where the environment has one. */

#define E200_SSH_ALIASES_MAX 32
#define E200_SSH_ALIAS_MAX 48

typedef struct {
    char alias[E200_SSH_ALIAS_MAX];
    char host[E200_SSH_HOST_MAX]; /* HostName; empty means the alias itself */
    char user[E200_SSH_USER_MAX];
    char port[8];
    char key_file[E200_SSH_PATH_MAX];
    bool proxy; /* ProxyJump or ProxyCommand was set */
} e200_ssh_alias;

typedef struct {
    e200_ssh_alias items[E200_SSH_ALIASES_MAX];
    int count;
    e200_ssh_alias any; /* settings for every host */
} e200_ssh_aliases;

/* Read the file. A missing file or NULL path gives no aliases. Returns
 * false only if the file exists and cannot be read. */
bool e200_ssh_aliases_load(e200_ssh_aliases *a, const char *path);

typedef enum {
    E200_SSH_RESOLVED = 0,
    E200_SSH_NEED_USER, /* no user given or configured */
    E200_SSH_BAD_TEXT,  /* not a host, alias or user@host[:port] */
    E200_SSH_PROXY      /* the alias needs a proxy, which is not supported */
} e200_ssh_resolve_result;

/* Turn what was typed, "alias", "user@alias", "host", "user@host:port" and
 * so on, into a target and the key file to use: the alias's, then the one
 * for every host, then default_key (may be NULL). Values typed win over
 * the configured ones. key_file receives "" when there is none. */
e200_ssh_resolve_result e200_ssh_resolve(const e200_ssh_aliases *a, const char *text,
                                         const char *default_key, e200_ssh_target *out,
                                         char *key_file, size_t key_cap);

typedef enum {
    E200_SSH_CONNECTING = 0, /* connecting, exchanging keys, logging in */
    E200_SSH_ASK_HOST,       /* the host key is new: e200_ssh_answer_host */
    E200_SSH_ASK_PASSWORD,   /* e200_ssh_answer_secret with the password */
    E200_SSH_ASK_PASSPHRASE, /* e200_ssh_answer_secret with the key's passphrase */
    E200_SSH_OPEN,           /* the shell is running */
    E200_SSH_CLOSED,         /* the shell ended */
    E200_SSH_FAILED          /* see the error */
} e200_ssh_state;

typedef enum {
    E200_SSH_OK = 0,
    E200_SSH_ERR_NO_SSH,      /* the target has no SSH */
    E200_SSH_ERR_CONNECT,     /* no TCP connection */
    E200_SSH_ERR_HANDSHAKE,   /* the key exchange failed */
    E200_SSH_ERR_HOST_CHANGED, /* the host key differs from the known one */
    E200_SSH_ERR_HOST_REFUSED, /* the user did not trust a new host key */
    E200_SSH_ERR_AUTH,        /* no way of logging in worked */
    E200_SSH_ERR_SHELL,       /* no shell channel */
    E200_SSH_ERR_BROKEN,      /* the connection broke while open */
    E200_SSH_ERR_CANCELLED
} e200_ssh_error;

typedef struct e200_ssh e200_ssh;

/* Start connecting to `target` with a terminal of cols x rows. key_file is
 * a private key to try first, or NULL or "" for none; known_hosts is the
 * known-hosts file, or NULL to ask about the host key on every connection. Returns
 * NULL if memory or threads ran out. With ops NULL the session fails at
 * once with E200_SSH_ERR_NO_SSH. */
e200_ssh *e200_ssh_new(const e200_ssh_ops *ops, const e200_ssh_target *target,
                       const char *key_file, const char *known_hosts, int cols, int rows);

/* Close the session. The worker finishes on its own. */
void e200_ssh_free(e200_ssh *s);

/* The state, and while FAILED, why. */
e200_ssh_state e200_ssh_poll(e200_ssh *s, e200_ssh_error *err);

/* True if the state changed or bytes arrived since the last call. */
bool e200_ssh_take_change(e200_ssh *s);

/* While ASK_HOST: the new key's type and fingerprint. */
void e200_ssh_host_key(e200_ssh *s, char type[E200_SSH_TYPE_MAX], char fp[E200_SSH_FP_MAX]);

/* Answer ASK_HOST. A trusted key is added to the known-hosts file. */
void e200_ssh_answer_host(e200_ssh *s, bool trust);

/* Answer ASK_PASSWORD or ASK_PASSPHRASE; NULL gives up logging in. The
 * secret is copied and wiped from memory once used. */
void e200_ssh_answer_secret(e200_ssh *s, const char *secret);

/* Take up to cap bytes the shell sent. Returns the count. */
size_t e200_ssh_read(e200_ssh *s, void *buf, size_t cap);

/* Queue bytes for the shell. Returns false, queueing nothing, if they do
 * not fit; the queue holds E200_SSH_OUT_MAX bytes. */
#define E200_SSH_OUT_MAX 4096
bool e200_ssh_write(e200_ssh *s, const void *data, size_t n);

/* Tell the remote side the terminal's new size. */
void e200_ssh_resize(e200_ssh *s, int cols, int rows);

/* ---- Known hosts, exposed for the tests ---------------------------------- */

typedef enum {
    E200_HOST_UNKNOWN = 0,
    E200_HOST_KNOWN,  /* the same key is on file */
    E200_HOST_CHANGED /* a different key is on file for this host and type */
} e200_host_check;

/* Look `host_port` ("host:port") up in the file; NULL or a missing file
 * knows no host. */
e200_host_check e200_known_hosts_check(const char *path, const char *host_port,
                                       const char *type, const char *fp);

/* Add a line to the file, creating it. Returns false if it cannot be written. */
bool e200_known_hosts_add(const char *path, const char *host_port, const char *type,
                          const char *fp);

#ifdef __cplusplus
}
#endif

#endif
