/* Notes on a server, edited as if in place (step 19g): a note opened from
 * Filer's window on the server is copied to the card and edited there,
 * and each save is sent back.
 *
 * The copy of `host`'s `/home/me/notes/a.md` is
 *
 *     ROOT/.esp200/remote/HOST/home/me/notes/a.md
 *
 * (HOST as Filer names the connection, with characters FAT refuses
 * changed to '_'), so that it is a note in the vault like any other: the
 * editor's session reopens it after a restart, while the dot keeps the
 * folder out of Filer's lists and the vault's index. Beside each copy a
 * small state file, `.a.md.e200rn`, keeps
 *
 *     esp200-rnote 1
 *     base <size> <mtime>    the server's file when last fetched or sent
 *     unsent 0|1             the copy has changes the server has not had
 *     conflict <path>        where those changes went instead (or "-")
 *
 * written whole each time through safefile.c.
 *
 * Opening (e200_rnote_fetch): the server's file is stat'ed; a copy that
 * matches it, or that has unsent changes, is opened as it is; otherwise
 * the file is copied down (fsjob.h: a temporary name, the time kept)
 * first.
 *
 * Sending (after e200_rnote_saved): the server's file is stat'ed again.
 * If it is still as the base says, the copy replaces it (fsjob.h again)
 * and its new size and time become the base. If it changed or went
 * away, it is left alone and the copy goes beside it as
 * `a (conflict 2026-11-27 2105).md`; later saves go to that file, until
 * the note is opened from the server again. A save made while not
 * connected to the host stays unsent, on the card and in the state file,
 * and is sent once Filer is connected to that host again
 * (e200_rnote_connected looks for them).
 *
 * The engine is ticked by Filer, which owns the connection; it uses the
 * server's file system (remote.h) only between Filer's own jobs. Nothing
 * here blocks on the network; the card's calls are small. */
#ifndef E200_RNOTE_H
#define E200_RNOTE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "e200/fs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_RNOTE_DIR ".esp200/remote"
#define E200_RNOTE_META ".e200rn"
/* Most notes waiting to be sent that are kept in memory; more are found
 * on the card again at the next connect. */
#define E200_RNOTE_QUEUE 32

typedef enum {
    E200_RNOTE_NOT = 0, /* not a copy of a note on a server */
    E200_RNOTE_SENT,    /* the server has what the copy holds */
    E200_RNOTE_UNSENT,  /* saved on the card, not yet on the server */
    E200_RNOTE_CONFLICT /* the server's note changed: sent beside it instead */
} e200_rnote_state;

typedef struct {
    uint64_t size; /* the server's file when last fetched or sent */
    int64_t mtime;
    bool unsent;
    char conflict[512]; /* the server's path the changes went to, or "" */
} e200_rnote_meta;

/* ---- Paths and the state file ---- */

/* The card's copy of `rpath` (absolute) on `host`. False if too long. */
bool e200_rnote_copy_path(const char *root, const char *host, const char *rpath, char *out,
                          size_t cap);

/* The other way: if `path` is a copy under `root`, its host (as a folder
 * name) and the server's path. Either output may be NULL. */
bool e200_rnote_parse(const char *root, const char *path, char *host, size_t hcap, char *rpath,
                      size_t rcap);

/* `host` as the folder of its copies. */
void e200_rnote_host_dir(const char *host, char *out, size_t cap);

/* The state file beside `copy`. Read: false if there is none or it is
 * damaged. Write: false if it could not be written. */
bool e200_rnote_meta_read(const char *copy, e200_rnote_meta *m);
bool e200_rnote_meta_write(const char *copy, const e200_rnote_meta *m);

/* The name the changes go to when the server's note changed:
 * "/d/a (conflict 2026-11-27 2105).md" for "/d/a.md" at `when` (local
 * time). */
void e200_rnote_conflict_path(const char *rpath, time_t when, char *out, size_t cap);

/* ---- The engine ---- */

typedef enum {
    E200_RNOTE_EV_NONE,
    E200_RNOTE_EV_OPEN,     /* the copy at *path is ready: open it */
    E200_RNOTE_EV_SENT,     /* *path's changes are on the server */
    E200_RNOTE_EV_CONFLICT, /* *path's changes went to *text (a name) instead */
    E200_RNOTE_EV_FAILED    /* opening failed: *text says why, *path the note */
} e200_rnote_event;

typedef struct e200_rnote e200_rnote;

/* NULL when memory runs out. */
e200_rnote *e200_rnote_new(const char *root);
void e200_rnote_free(e200_rnote *r);

/* Ask `fn` whether the editor holds unsaved changes to a copy, so that
 * opening it again does not fetch the server's file over them. */
void e200_rnote_set_editing(e200_rnote *r, bool (*fn)(void *ctx, const char *path), void *ctx);

/* Start opening `rpath` on `host`: the event OPEN follows from the tick.
 * False if something else is under way. */
bool e200_rnote_fetch(e200_rnote *r, const char *host, const char *rpath);

/* The editor saved `path`: if it is a copy, it is now unsent. */
void e200_rnote_saved(e200_rnote *r, const char *path);

/* The state of `path` (NOT for a file that is not a copy). */
e200_rnote_state e200_rnote_state_of(e200_rnote *r, const char *path);

/* True if `path` is known to wait to be sent; reads nothing from the
 * card, for drawing lists. */
bool e200_rnote_queued(const e200_rnote *r, const char *path);

/* Filer is connected to `host`: look on the card for its unsent copies. */
void e200_rnote_connected(e200_rnote *r, const char *host);

/* The connection is going: stop what uses it (a copy half made is
 * removed; a note being sent stays unsent). */
void e200_rnote_disconnected(e200_rnote *r);

/* True while an opening or a sending is under way. */
bool e200_rnote_busy(const e200_rnote *r);

/* True if something waits to be sent to `host` (a folder name or as
 * Filer names it). */
bool e200_rnote_waiting(e200_rnote *r, const char *host);

/* Let time pass. `rfs` is the server's file system, or NULL when not
 * connected (or Filer is using it), and `host` its name. An event's
 * strings stay valid until the next call. */
e200_rnote_event e200_rnote_tick(e200_rnote *r, const e200_fs *rfs, const char *host,
                                 const char **path, const char **text);

#ifdef __cplusplus
}
#endif

#endif
