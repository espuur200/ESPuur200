/* Filer's remote side (step 19d): a server reached by SSH and spoken to
 * with SFTP, through the SSH client's file requests (ssh.h), so that the
 * screen never waits on the network.
 *
 * e200_remote_new joins or opens the SSH connection to the host, then
 * learns the user's home directory. A directory is read in the
 * background (e200_remote_read), a batch of entries a request, links
 * followed; once read, it is what the remote file system (e200_remote_fs)
 * lists, so that Filer's windows (filer.h) work on it as on the card: a
 * window's listing, sort and filter are made from it in one step.
 *
 * The remote file system (step 19e) does every call of fs.h without
 * waiting: a call answers AGAIN until the server's answer has come, and
 * is made again to take it. The window's own directory is listed (and
 * stat'ed) from its last reading; other directories are read for the
 * caller and handed over once. Writes are sent ahead (four at a time)
 * and acknowledged later, an error showing at a later write or at close;
 * reads are asked for ahead. A file whose close is called is closed in
 * the background if the caller does not come back. Links are listed and
 * stat'ed as what they point to, with `link` set.
 *
 * The caller ticks it; nothing here blocks. */
#ifndef E200_REMOTE_H
#define E200_REMOTE_H

#include <stdbool.h>

#include "e200/fs.h"
#include "e200/ssh.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_REMOTE_NAME_MAX 64

typedef enum {
    E200_REMOTE_CONNECTING = 0,
    E200_REMOTE_ASK_HOST,       /* the SSH handle's questions: answer them there */
    E200_REMOTE_ASK_PASSWORD,
    E200_REMOTE_ASK_PASSPHRASE,
    E200_REMOTE_READY,          /* SFTP is open and the home directory known */
    E200_REMOTE_FAILED          /* see the error; the remote is of no further use */
} e200_remote_state;

typedef struct e200_remote e200_remote;

/* Start connecting to `target`, shown as `name` (an alias, or user@host).
 * key_file and known_hosts as for e200_ssh_new. NULL when memory runs out. */
e200_remote *e200_remote_new(const e200_ssh_ops *ops, const e200_ssh_target *target,
                             const char *key_file, const char *known_hosts, const char *name);

/* Disconnect (the connection itself ends once the terminal has left it
 * too). NULL is allowed. */
void e200_remote_free(e200_remote *r);

/* Take answers and send the next requests. True if something changed
 * that the screen shows (the state, a reading finished). */
bool e200_remote_tick(e200_remote *r);

e200_remote_state e200_remote_state_of(const e200_remote *r, e200_ssh_error *err);

/* The SSH handle, for its questions (e200_ssh_host_key, e200_ssh_answer_*). */
e200_ssh *e200_remote_ssh(e200_remote *r);

const char *e200_remote_name(const e200_remote *r);

/* The user's home directory on the server, once READY: "/home/me". */
const char *e200_remote_home(const e200_remote *r);

/* Start reading the directory `dir` (absolute), in place of a reading
 * under way. False if not READY or the path is too long. */
bool e200_remote_read(e200_remote *r, const char *dir);

/* True while a reading is under way. */
bool e200_remote_reading(const e200_remote *r);

/* True once when a reading has ended, with how (*err) and its directory.
 * On success the remote file system lists it; on failure it keeps the
 * one before. */
bool e200_remote_read_done(e200_remote *r, e200_fs_err *err, const char **dir);

/* True while the remote file system still has work of its own: a call
 * or a close finishing in the background (fs.h), answers to drop. Tick it
 * meanwhile. */
bool e200_remote_busy(const e200_remote *r);

/* The most entries a directory read keeps; more are dropped and Filer's
 * window marks the list cut. */
#define E200_REMOTE_MAX_ENTRIES 5001

/* The server as a file system (see above). Valid while the remote is. */
const e200_fs *e200_remote_fs(e200_remote *r);

#ifdef __cplusplus
}
#endif

#endif
