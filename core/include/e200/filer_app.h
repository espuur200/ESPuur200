/* Filer, the file manager, after the HP 200LX Filer (User's Guide,
 * chapter 22) and the Connectivity Pack's (step 19): the card, and a
 * server over SSH in one window (19d; copying to and from it is 19e).
 *
 * The screen is one window, or two side by side (F7) where the screen
 * has 76 columns or more; on a narrower one F7 shows the other window in
 * its place, each keeping its directory. A window has a title row (the
 * directory and filter at the left, "Local" at the right), the list, and
 * the foot row under both (counts, bytes and the room left).
 *
 * Keys, Filer's where it has them:
 *
 *   Up Down PgUp PgDn Home End   choose
 *   Enter          open a directory, ".." goes up; a note opens in the
 *                  editor, another file in File View
 *   Esc, Backspace up one directory
 *   Space          tag or untag (then down one)
 *   a letter       the next entry whose name starts with what was typed
 *   Left Right Tab the other window
 *   Del            Delete
 *   F1 Help, F2 Copy, F3 Move, F4 Filter, F5 Goto, F7 Split (Full, or
 *   Other on a narrow screen), F8 File View (Sync and Unsync in the
 *   tree), F9 Directory Tree and File List, F6 Remote (Local in the
 *   window on the server), F10 Connect (Disconnect when connected).
 *   Ctrl+Q closes.
 *   Alt alone or Menu: File (with Backup), View (with Local and Remote),
 *   Options (with Text Search), Comms (Connect, Disconnect), Quit, Help.
 *
 * Connect (F10) offers the hosts of the SSH alias file, as the terminal's
 * connect screen does, and a place to type user@host[:port]; Up and Down
 * pick one, Enter connects. The host key and the password or passphrase
 * are asked in boxes; a connection the terminal has open to the same
 * host is joined without asking again. Once in, the window shows the
 * user's home directory on the server, "Remote" at its right and the
 * host's name before the path, and the status row says the connection's
 * state. F6 takes the window back to the card and returns it to where it
 * was on the server; only one window shows the server. A directory on the
 * server is read in the background, its listing shown once it has come.
 * Disconnect, or a connection that breaks, takes the window back to the
 * card. Copy and Move go between the card and the server both ways, and
 * Delete, Rename, Create Dir and Backup work on the server (19e); a place
 * typed for Copy, Move or Backup is then on the other window's side, from
 * its directory. A note on the server opens in the editor through a copy
 * on the card, each save sent back (rnote.h, 19g). Text Search, File
 * View and the tree are on the card only for now.
 *
 * The Directory Tree (F9) shows three levels of directories below the
 * window's; Enter goes into one and the tree stays. Sync (F8 in the tree)
 * makes the other window list the directory chosen in the tree as the
 * choice moves. Backup copies what the window's directory holds into
 * another, leaving unchanged files alone if asked. Text Search lists the
 * files of the directory that have a text, to view them.
 *
 * Copy and Move work on the tagged entries, or the chosen one when none
 * is tagged, and go to the other window's directory unless another place
 * (or, for one entry, a new name) is typed. A directory typed that does
 * not exist is offered to be made. The work is a job (fsjob.h) that runs
 * from the tick, with a box showing the progress; Esc stops it. */
#ifndef E200_FILER_APP_H
#define E200_FILER_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/dialog.h"
#include "e200/filer.h"
#include "e200/fsjob.h"
#include "e200/hal.h"
#include "e200/help.h"
#include "e200/host.h"
#include "e200/menu.h"
#include "e200/profile.h"
#include "e200/remote.h"
#include "e200/rnote.h"
#include "e200/app.h"
#include "e200/ssh.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The most of a file File View reads. */
#define E200_FILER_VIEW_MAX (1024 * 1024)

typedef enum {
    E200_FILER_MAIN,
    E200_FILER_MENU,
    E200_FILER_DIALOG,
    E200_FILER_HELP,
    E200_FILER_VIEW,    /* File View */
    E200_FILER_JOB,     /* a job runs; its box is shown */
    E200_FILER_SEARCH,  /* Text Search reads the files; its box is shown */
    E200_FILER_RESULTS, /* Text Search Results */
    E200_FILER_CONNECT  /* Connect: the hosts to choose from */
} e200_filer_mode;

typedef struct {
    e200_display_profile profile;
    int font_px;
    e200_host *host; /* for opening a note in the editor; may be NULL */
    char root[E200_PATH_MAX];
    e200_filer_opts opts;
    e200_filer_pane pane[2];
    int active;
    bool split;  /* both windows shown, where there is room */
    bool narrow; /* the last screen drawn had no room for two */
    int rows;    /* list rows at the last draw, for paging */
    int content_cols, content_rows; /* the content region at the last draw */
    const void *font; /* the font at the last draw */
    e200_filer_mode mode;
    char msg[64]; /* on the status row until the next key */
    bool free_known; /* the room left on the card, read with the lists */
    uint64_t free_bytes;
    char typed[32]; /* a name being typed to find it */
    size_t typed_len;

    e200_menu_state menu;
    e200_help help;
    e200_dialog dlg;
    int dlg_kind;
    e200_dlg_control ctl[E200_DLG_MAX_CONTROLS];
    e200_dlg_spec spec;
    char line[2][E200_DLG_TEXT_MAX];

    /* A Copy or Move waiting for an answer about its target. */
    e200_fsjob_kind job_kind;
    char job_target[E200_PATH_MAX];

    e200_fsjob *job;
    bool job_asked; /* the question about a file at the target is shown */
    bool job_backup; /* the job is a Backup */
    bool backup_files_only, backup_unchanged, backup_overwrite;
    bool make_for_backup; /* the directory being offered is Backup's target */

    /* Sync: the window in a tree, whose other window lists the directory
     * chosen in it. */
    bool sync;
    int sync_pane;

    /* Text Search, and its results. */
    e200_filer_search *search;
    char search_text[E200_DLG_TEXT_MAX];
    char search_files[E200_FILER_FILTER_MAX];
    char search_dir[E200_PATH_MAX];   /* the directory searched, full */
    char search_shown[E200_PATH_MAX]; /* as shown */
    size_t res_sel, res_top;
    bool view_from_results; /* File View goes back to the results */
    uint64_t job_drawn_ms;
    long long job_start_ms; /* for the log line at its end */

    /* File View. */
    char *view;
    size_t view_len;
    bool view_cut; /* the file was longer than E200_FILER_VIEW_MAX */
    char view_name[128];
    size_t *view_lines; /* where each screen line starts */
    size_t view_nlines, view_top;
    int view_width; /* the width the lines were made for */
    const void *view_font;

    /* The server (step 19d). */
    const e200_ssh_ops *ssh_ops;
    char ssh_key[E200_PATH_MAX];
    const char *known_hosts; /* not owned; NULL: asked every time */
    const char *ssh_config;  /* not owned; NULL: no aliases */
    e200_remote *remote;
    int remote_pane;  /* the window on the server, or -1 */
    int connect_pane; /* the window to show the server in once connected, or -1 */
    char local_rel[2][E200_PATH_MAX]; /* a window's place on the card while on the server */
    char remote_rel[E200_PATH_MAX];   /* the place on the server, kept across F6 */
    bool remote_rel_known;
    bool answered; /* a question was answered: wait for the connection to move */
    /* A move on the server, waiting for its directory to be read. */
    bool rgo;
    int rgo_pane;
    bool rgo_switch; /* the window comes to the server with it */
    char rgo_rel[E200_PATH_MAX];
    char rgo_select[E200_PATH_MAX];
    /* Rename or Create Dir on the server, waiting for its answer. */
    int pend;    /* 0 none, 1 rename, 2 create */
    char pend_a[E200_PATH_MAX], pend_b[E200_PATH_MAX];
    char pend_select[E200_PATH_MAX]; /* chosen in the window once done */
    /* The file system a job writes to. */
    const e200_fs *job_dst;
    /* Connect's box. */
    e200_ssh_aliases *aliases;
    char conn_text[E200_DLG_TEXT_MAX];
    int conn_sel; /* the host chosen in the list, or -1 */
    int conn_top;
    char conn_msg[48];
    /* Notes on the server, edited through a copy on the card (19g). */
    e200_rnote *rn;
    bool rn_connected; /* rn was told of the connection */
    e200_app_remote notes; /* for the editor */
} e200_filer_app;

/* Filer on the files under `root` (the card on the device); `host` is
 * where it opens notes in the editor (may be NULL). Nothing is read until
 * it first comes to the front (the host app's `shown`). */
void e200_filer_app_init(e200_filer_app *a, const e200_display_profile *profile, e200_host *host,
                         const char *root);
void e200_filer_app_close(e200_filer_app *a);

/* SSH for the remote window: the target's ops (NULL for none), the key
 * file to try (may be NULL; copied), the known-hosts file (NULL: asked
 * every time) and the alias file (NULL for none), as the terminal has
 * them; those two must outlive the app. */
void e200_filer_app_set_ssh(e200_filer_app *a, const e200_ssh_ops *ops, const char *key_file,
                            const char *known_hosts, const char *ssh_config);

/* Notes on the server (rnote.h): what the editor is given
 * (e200_app_set_remote), and how Filer asks the editor whether a copy has
 * unsaved changes (e200_app_editing). */
const e200_app_remote *e200_filer_app_notes(e200_filer_app *a);
void e200_filer_app_set_editing(e200_filer_app *a, bool (*fn)(void *ctx, const char *path),
                                void *ctx);

/* Filer on the host: self is an e200_filer_app. */
extern const e200_host_app e200_filer_host_app;

#ifdef __cplusplus
}
#endif

#endif
