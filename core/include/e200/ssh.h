/* SSH client: connections to remote hosts, each run on a worker thread,
 * carrying a shell for the terminal and SFTP for Filer.
 *
 * The protocol itself comes from the target (e200_ssh_ops in hal.h). This
 * module makes the TCP connection, checks the server's host key against
 * the known-hosts file, logs in with a key file or a password, and moves
 * the shell's bytes and the file requests, so the caller never waits on
 * the network: it polls the state, answers questions (a new host key, a
 * password), reads what has arrived, queues what is typed and sends file
 * requests whose answers it takes later.
 *
 * One connection per host. A handle (e200_ssh) is the terminal's shell or
 * Filer's SFTP; a second handle for the same user, host and port joins the
 * connection the first one opened, without logging in again, and either
 * may answer its questions. The worker owns the session (libssh2 allows
 * one thread only) and serves the shell and the file requests in turn.
 * The connection ends when the last handle is freed.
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

#include <stdint.h>

#include "e200/fs.h"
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
    E200_SSH_OPEN,           /* the shell is running, or SFTP is ready */
    E200_SSH_CLOSED,         /* the shell ended (the connection may go on) */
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
    E200_SSH_ERR_CANCELLED,
    E200_SSH_ERR_SFTP         /* no SFTP subsystem, or its channel broke */
} e200_ssh_error;

typedef struct e200_ssh e200_ssh;

/* A shell on `target` with a terminal of cols x rows: on the connection
 * to that user, host and port if one is open (or opening) and has no
 * shell, otherwise on a new one. key_file is a private key to try first,
 * or NULL or "" for none; known_hosts is the known-hosts file, or NULL to
 * ask about the host key on every connection; both are used only by a new
 * connection. Returns NULL if memory or threads ran out. With ops NULL the
 * handle fails at once with E200_SSH_ERR_NO_SSH. */
e200_ssh *e200_ssh_new(const e200_ssh_ops *ops, const e200_ssh_target *target,
                       const char *key_file, const char *known_hosts, int cols, int rows);

/* SFTP on `target`, joining a connection as e200_ssh_new does. OPEN once
 * the subsystem is ready for requests. */
e200_ssh *e200_ssh_new_sftp(const e200_ssh_ops *ops, const e200_ssh_target *target,
                            const char *key_file, const char *known_hosts);

/* Close the handle's shell or SFTP; requests not yet taken are dropped and
 * files left open are closed. The connection ends, on the worker, once no
 * handle is left. */
void e200_ssh_free(e200_ssh *s);

/* True if the two handles share one connection. */
bool e200_ssh_same_connection(const e200_ssh *a, const e200_ssh *b);

/* The handle's state, and while FAILED, why: the connection's while it is
 * being made or has failed, then the shell's or the SFTP channel's. */
e200_ssh_state e200_ssh_poll(e200_ssh *s, e200_ssh_error *err);

/* True if the state changed, bytes arrived or an answer came since the
 * last call. */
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

/* ---- File requests over SFTP ----------------------------------------------
 *
 * A request is copied into the connection's queue and carried out by the
 * worker, between the shell's reads; its answer waits until taken. Files
 * and directories are opened as small handles, valid until closed or the
 * SFTP handle is freed. Every request answers with an e200_fs_err; LOST
 * means the SFTP channel broke or timed out, after which the handle is
 * FAILED and the rest of the queue answers LOST too. OpenSSH answers most
 * refusals as a plain failure; the worker looks again for EXISTS (RENAME,
 * MKDIR) and NOT_EMPTY (RMDIR). */

#define E200_SFTP_PATH_MAX 512
#define E200_SFTP_DATA_MAX 32768 /* most bytes for one READ or WRITE */
#define E200_SFTP_QUEUE 8         /* requests sent and not yet taken */
#define E200_SFTP_HANDLES 8       /* files and directories open at once */

typedef enum {
    E200_SFTP_STAT = 0,   /* path: info, links followed */
    E200_SFTP_LSTAT,      /* path: info of a link itself */
    E200_SFTP_STAT_LINK,  /* path: info, links followed with `link` set (one that
                           * points nowhere stays LINK) */
    E200_SFTP_REALPATH,   /* path: the absolute path in name; "." is home */
    E200_SFTP_OPENDIR,    /* path: handle */
    E200_SFTP_READDIR,    /* handle: name and info ("." and ".." skipped), or end */
    E200_SFTP_READDIR_MANY, /* handle, path (the directory's), len: as many entries as
                             * fit in len bytes of data (see e200_sftp_dirent), links
                             * followed; end when the directory has no more */
    E200_SFTP_OPEN_READ,  /* path: handle */
    E200_SFTP_OPEN_WRITE, /* path: handle; a new file, or an existing one emptied */
    E200_SFTP_READ,       /* handle, len: len and the bytes read, 0 and end at the end */
    E200_SFTP_WRITE,      /* handle, len and the bytes */
    E200_SFTP_CLOSE,      /* handle */
    E200_SFTP_SET_MTIME,  /* path, mtime */
    E200_SFTP_RENAME,     /* path to path2; EXISTS if path2 is there */
    E200_SFTP_REPLACE,    /* path to path2, which may exist; atomic on OpenSSH */
    E200_SFTP_REMOVE,     /* path, a file or a link */
    E200_SFTP_MKDIR,      /* path */
    E200_SFTP_RMDIR       /* path */
} e200_sftp_op;

typedef struct {
    e200_sftp_op op;
    char path[E200_SFTP_PATH_MAX];
    char path2[E200_SFTP_PATH_MAX];
    int handle;    /* sent for READDIR, READ, WRITE, CLOSE; answered by the opens */
    int64_t mtime; /* SET_MTIME */
    size_t len;    /* READ: the most wanted; WRITE: the bytes given */
    /* The answer. */
    e200_fs_err err;
    e200_fs_info info; /* STAT, LSTAT, READDIR */
    char name[E200_SFTP_PATH_MAX]; /* READDIR, REALPATH */
    bool end;          /* READDIR: no more entries; READ: the end of the file */
} e200_sftp_req;

/* READDIR_MANY's data: entries one after another, each this header and
 * the name's bytes (no NUL). A link's info is of what it points to, with
 * `link` set; one that points nowhere stays LINK. */
typedef struct {
    e200_fs_info info;
    uint16_t name_len;
} e200_sftp_dirent;

/* The entry at *pos of READDIR_MANY's data (len bytes long): its header
 * into *out and its name (name_len bytes, not NUL-ended) returned, *pos
 * moved past it. NULL at the end. */
const char *e200_sftp_dirent_next(const void *data, size_t len, size_t *pos,
                                  e200_sftp_dirent *out);

/* Queue a request, with WRITE's bytes in data. Returns its id (never 0),
 * or 0 if the handle is not an OPEN SFTP one, the queue is full, a path or
 * the length is too long, or memory ran out. */
unsigned e200_ssh_sftp_send(e200_ssh *s, const e200_sftp_req *req, const void *data);

/* If request `id` is answered: copy the answer into *out, READ's and
 * READDIR_MANY's bytes into data (room for the len asked; may be NULL otherwise), forget the
 * request, and return true. */
bool e200_ssh_sftp_take(e200_ssh *s, unsigned id, e200_sftp_req *out, void *data);

/* True if request `id` has its answer, waiting to be taken. */
bool e200_ssh_sftp_answered(e200_ssh *s, unsigned id);

/* Requests sent and not yet taken. */
int e200_ssh_sftp_pending(e200_ssh *s);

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
