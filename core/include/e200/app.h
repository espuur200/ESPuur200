/* The editor application: one note on screen at a time, with the status
 * bar, key bar, key bindings and prompts around the editor engine, plus the
 * ways of moving between notes: links, history, a file browser and a quick
 * switcher. When it is given a completion client it also offers the next
 * words as ghost text after a pause in typing, and when it is given a
 * converter it takes Japanese input. */
#ifndef E200_APP_H
#define E200_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/chatpane.h"
#include "e200/complete.h"
#include "e200/dialog.h"
#include "e200/help.h"
#include "e200/editor.h"
#include "e200/fb.h"
#include "e200/hal.h"
#include "e200/ime.h"
#include "e200/menu.h"
#include "e200/notesearch.h"
#include "e200/profile.h"
#include "e200/speech.h"
#include "e200/vault.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Messages must fit the 14 usable cells of the key bar's info field. */
#define E200_APP_MSG_MAX 15
#define E200_APP_HISTORY 32
#define E200_APP_INPUT_MAX 128
/* Character Size's choices: room in its dialog beside OK and Cancel. */
#define E200_APP_SIZES_MAX (E200_DLG_MAX_CONTROLS - 2)
/* Longest suggestion shown, in bytes. */
#define E200_APP_GHOST_MAX 400

typedef enum {
    E200_APP_EDIT,
    E200_APP_CONFIRM_QUIT,   /* unsaved changes: Memo's exit box, Yes, No or Cancel */
    E200_APP_CONFIRM_CREATE, /* a note or folder to be made: waiting for Y or N */
    E200_APP_BROWSER,        /* file browser */
    E200_APP_NEW_NAME,       /* file browser, typing the name of a new note */
    E200_APP_SWITCHER,       /* quick switcher */
    E200_APP_HELP,           /* the help pages (F1) */
    E200_APP_MENU,           /* the menu bar over the note (Alt alone, Menu) */
    E200_APP_DIALOG,         /* a dialog box over the note (Find, Goto, a message) */
    E200_APP_RESULTS         /* a list of places: notes found, backlinks, headings */
} e200_app_mode;

typedef struct {
    char *path;
    size_t cursor;
} e200_nav_entry;

/* Pause in typing after which the session is written, and the longest it
 * waits while typing goes on (see e200_app_set_session). */
#define E200_APP_SESSION_PAUSE_MS 2000
#define E200_APP_SESSION_MAX_WAIT_MS 30000
/* After a failed write, the next try. */
#define E200_APP_SESSION_RETRY_MS 10000

/* What the session file records, as far as deciding when to write it
 * goes: which note is open, the state of its text and the input mode. */
typedef struct {
    unsigned doc;        /* app->doc_serial */
    unsigned long edits; /* the editor's edit count */
    size_t undo;         /* undo records: changes with undo and redo */
    bool modified;
    bool japanese; /* Japanese input on */
    int font_px;   /* Character Size */
} e200_session_mark;

typedef struct {
    e200_nav_entry items[E200_APP_HISTORY];
    int count;
} e200_nav_stack;

/* Notes on a server, edited through a copy on the card (rnote.h, step
 * 19g): Filer tells the editor what happens to a copy, and hears of its
 * saves. `state` answers an e200_rnote_state. */
typedef struct {
    void *ctx;
    void (*saved)(void *ctx, const char *path);
    int (*state)(void *ctx, const char *path);
} e200_app_remote;

/* Dictation (Ctrl+D): another part records and turns speech into text (the
 * capture app, capture_app.h); the editor starts and stops it and puts the
 * text at the cursor when it comes. `poll` answers E200_APP_DICT_*. */
enum {
    E200_APP_DICT_IDLE = 0,
    E200_APP_DICT_RECORDING,
    E200_APP_DICT_WAITING,
    E200_APP_DICT_DONE,  /* *text holds the text, the caller's to free */
    E200_APP_DICT_FAILED /* why says why */
};
typedef struct {
    void *ctx;
    bool (*start)(void *ctx, const char *where);
    void (*stop)(void *ctx);
    int (*poll)(void *ctx, char **text, char *why, size_t why_cap);
} e200_app_dictation;

typedef struct {
    e200_editor ed;
    e200_rowcache rows; /* the note's rows as last drawn (editor.h) */
    e200_display_profile profile;
    int font_px;
    char root[E200_PATH_MAX]; /* the vault folder */
    char path[E200_PATH_MAX]; /* the note being edited */
    char name[64];            /* its name as shown in the status bar */
    char msg[E200_APP_MSG_MAX];
    e200_app_mode mode;

    e200_nav_stack back, forward;
    char pending[E200_PATH_MAX]; /* note waiting for a create confirmation */
    e200_app_mode resume;        /* where to return if the answer is no */

    /* File browser. */
    char dir[E200_PATH_MAX];
    e200_dir_list list;

    /* Quick switcher. */
    e200_vault_index index;
    size_t *matches; /* positions in index.paths that match the input */
    size_t match_count;

    /* Shared by the browser and the switcher. */
    size_t sel, scroll;
    e200_help help; /* the help pages (F1) */
    e200_menu_state menu;

    /* Dialogs: the one open, which it is, and what Find, Replace and
     * Goto remember from one use to the next. */
    e200_dialog dlg;
    int dlg_kind;
    char find_text[E200_DLG_TEXT_MAX];
    char repl_text[E200_DLG_TEXT_MAX];
    bool find_case;
    bool find_back; /* the last search went backward (Prev) */
    char goto_text[16];
    bool overtype; /* Ins: typing replaces the character at the cursor (Memo's REPLACE) */
    /* View and Format, after Memo's. */
    int wrap_cols;     /* the right margin in cells; 0 for the window's width */
    bool ruler;        /* a ruler row above the text */
    bool hide_status;  /* no status row: one more row of text */
    bool show_ends;    /* a pilcrow at each line end (Memo's Ctrl Characters) */
    bool insert_file;  /* the quick switcher inserts the note chosen (Insert) */
    char saveas_path[E200_PATH_MAX]; /* Save As waiting for Replace? */
    /* The File menu: its items, with the notes used last at its foot. */
    e200_menu menus[9];
    e200_menu_item file_menu[12];
    char recent_label[2][48];
    char recent_path[2][E200_PATH_MAX];
    e200_dlg_control size_controls[E200_DLG_MAX_CONTROLS];
    char size_label[E200_APP_SIZES_MAX][32];
    int size_px[E200_APP_SIZES_MAX]; /* the sizes Character Size lists */
    int n_sizes;
    e200_dlg_spec size_spec;
    char input[E200_APP_INPUT_MAX];
    size_t input_len;

    /* Completion. The ghost is a suggestion shown after the cursor; it is
     * not part of the text until it is accepted. */
    e200_complete *ai;  /* NULL when completion is not set up; not owned */
    bool ai_on;         /* the user's switch (F2) */
    int ai_delay_ms;    /* pause in typing before a suggestion is asked for */
    bool ai_armed;      /* the text changed: ask once the pause has passed */
    bool ai_touched;    /* a key was pressed since the last tick */
    bool ai_busy;       /* a request is in flight */
    char ai_tail[E200_COMPLETE_TAIL_MAX]; /* end of the text the request was made for */
    size_t ai_tail_len;
    uint64_t ai_idle_from; /* time of the tick after the last key */
    uint64_t ai_retry_at;  /* after a failure, no new request before this time */
    char ghost[E200_APP_GHOST_MAX];
    size_t ghost_len;
    size_t ghost_skip;  /* bytes of the suggestion already typed or accepted */

    /* Japanese input, for the note and for the name fields. What is being
     * composed is not part of the text until it is settled. */
    e200_ime ime;

    /* Conversion by the language model, through the completion client:
     * asked for when a conversion in the note starts, offered (Tab) when
     * it arrives. */
    bool conv_busy;                         /* a request is in flight */
    char conv_kana[E200_KKC_READING_MAX];   /* the kana last asked about */
    size_t conv_kana_len;

    /* The session file (session.h): the open note, the cursor and a
     * recovery copy of unsaved text. */
    const char *session_file;    /* NULL when there is none; not owned */
    unsigned doc_serial;         /* counts the notes opened */
    e200_session_mark session_kept; /* what the file holds */
    e200_session_mark session_seen; /* the state at the last tick */
    uint64_t session_changed_at;    /* when session_seen last changed */
    uint64_t session_dirty_since;   /* when the state first differed from the file */
    uint64_t session_retry_at;      /* after a failed write, no new one before this */
    bool session_failed;            /* the last write failed */

    /* Searches of the vault and the note's headings (notesearch.h), shown
     * as a list of places in E200_APP_RESULTS. The last search or list of
     * backlinks is kept, to come back to; the headings only while shown. */
    e200_ns found;
    int found_kind;              /* 0 none yet, else what `found` holds */
    size_t found_sel, found_scroll;
    char found_what[E200_DLG_TEXT_MAX]; /* the text searched for, or the note linked to */
    char search_text[E200_DLG_TEXT_MAX];
    bool search_case;
    e200_ns heads;
    bool showing_heads; /* the list shown is the headings */

    /* Linked notes for completion: the text sent with each request,
     * worked out again when the links before the cursor change. */
    char *linked;
    size_t linked_len;
    uint32_t linked_key; /* a hash of the links and the note they came from */

    /* The note as a copy of one on a server (rnote.h). */
    const e200_app_remote *remote; /* NULL when there is no Filer; not owned */
    bool is_copy;                  /* the note open is such a copy */
    int remote_seen;               /* its state at the last tick */

    /* Dictation. */
    const e200_app_dictation *dictation; /* NULL for none; not owned */
    int dict_seen;                       /* its state at the last tick */
    char dict_note[E200_PATH_MAX];       /* the note it was started in */
    char *dict_pending;                  /* text waiting for the input method to finish */

    /* Reading aloud (speech.h). */
    e200_reader *reader; /* NULL for none (no speaker); not owned */
    int reader_seen;     /* its state at the last tick */

    /* The conversation with Hermes beside the note (chatpane.h): shown or
     * not, and whether it has the keys. Side by side on a wide screen, in
     * place of the note on a narrow one. */
    e200_chatpane *chat; /* NULL until set up or first shown */
    bool chat_shown, chat_focus;
    unsigned chat_saves; /* the pane's saves seen */
} e200_app;

/* Open `path` with `root` as the vault folder. A path that does not exist
 * yet starts an empty note that is created on the first save. Returns
 * false, with a short reason in app->msg, if the file exists but cannot be
 * read; the app must not be used in that case. */
bool e200_app_open(e200_app *app, const e200_display_profile *profile, const char *root,
                   const char *path);
void e200_app_close(e200_app *app);

/* Start again after the app host closed the app (F8 and its question):
 * back to the note, with changes the user chose not to save dropped, so
 * the note is as it was last saved. */
void e200_app_reopen(e200_app *app);

/* Open the note at `path` from elsewhere (Filer), as following a link
 * does: the note on screen is saved first and kept in the history. The
 * note already open is read again from the file, unless it has unsaved
 * changes. Any list, menu or dialog is closed. False, with a reason in app->msg, if
 * it cannot be opened (or a question waits), and nothing changes. */
bool e200_app_open_file(e200_app *app, const char *path);

/* Hear of notes that are copies of a server's (Filer's rnote.h). */
void e200_app_set_remote(e200_app *app, const e200_app_remote *remote);

/* Dictation for Ctrl+D (NULL: Ctrl+D says there is none). */
void e200_app_set_dictation(e200_app *app, const e200_app_dictation *d);

/* The reader for Ctrl+R (NULL: Ctrl+R says there is no speaker). The app
 * does not own it: free it after e200_app_close. */
void e200_app_set_reader(e200_app *app, e200_reader *r);

/* True if `path` is the note open and it has unsaved changes. */
bool e200_app_editing(const e200_app *app, const char *path);

/* Apply one key press. Returns false when the app should exit. */
bool e200_app_handle_key(e200_app *app, const e200_key_event *ev);

/* Draw the whole screen. */
void e200_app_render(e200_app *app, e200_fb *fb);

/* Give the app a completion client, or NULL for none. The app does not own
 * it: free it after e200_app_close. delay_ms is the pause in typing before
 * a suggestion is asked for. */
void e200_app_set_completion(e200_app *app, e200_complete *client, int delay_ms);

/* The conversation pane's Hub (url and key, copied; empty for none), and
 * the clock and random numbers for a conversation's ID. */
void e200_app_set_chat(e200_app *app, const char *hub_url, const char *key,
                       int64_t (*unix_time)(void), void (*random)(void *, size_t));

/* Show the conversation pane with the keys in it (Fn+5). */
void e200_app_show_chat(e200_app *app);

/* Give the app a converter for Japanese input, or NULL for none. The app
 * does not own it: free it after e200_app_close. */
void e200_app_set_japanese(e200_app *app, e200_kkc *kkc);

/* Let time pass: start a request when the pause is over or a Japanese
 * conversion has begun, and pick up the answer as it arrives. now_ms is a clock that never goes
 * backwards; online says whether the network is up. Call it after every
 * key and regularly between keys. Returns true if the screen needs to be
 * drawn again. */
bool e200_app_tick(e200_app *app, uint64_t now_ms, bool online);

/* True while the app is waiting to ask for a suggestion or a conversion,
 * or for one to arrive, which is when e200_app_tick should be called
 * often. */
bool e200_app_wants_tick(const e200_app *app);

/* Keep the session in `file` (see session.h), or in none when NULL; the
 * string must outlive the app. From now on e200_app_tick writes it after a
 * pause in typing of E200_APP_SESSION_PAUSE_MS once the note or its text
 * has changed (at the latest E200_APP_SESSION_MAX_WAIT_MS after the first
 * change), and quitting writes it at once. While the note has unsaved
 * changes the file holds the whole text. Notes outside the vault are not
 * recorded. */
void e200_app_set_session(e200_app *app, const char *file);

/* Bring back the session in the file given to e200_app_set_session. If it
 * holds unsaved text, its note is opened and the text put in place of the
 * note's as one undo step, so that Ctrl+Z goes back to the saved note; it
 * stays unsaved until the user saves it, and app->msg says "Recovered".
 * Otherwise the session's note is opened at its cursor, unless `keep_note`
 * (the caller asked for a note of its own) or the note is gone. Returns
 * true if the screen changed. */
bool e200_app_resume(e200_app *app, bool keep_note);

/* Write the session now, with the cursor where it is: before the power
 * goes (deep standby). Returns false, with "Backup failed" in app->msg, if
 * it could not be written, or if there is no session file and the note
 * has unsaved changes. */
bool e200_app_checkpoint(e200_app *app);

/* Open `path` (or untitled.md in the storage root when NULL) with the
 * terminal beside it on the app host (host.h), and run until the user
 * quits. Returns a process exit status. */
int e200_app_run(const char *path);

/* The same in parts, for a target whose own loop calls the program and
 * which must never wait (a web page, web/): start opens everything and
 * draws (false, with nothing to stop, if it cannot), each step waits for a
 * key as e200_hal_key_wait does, handles what has come and draws (false
 * once the user quits), and stop closes everything. One run at a time. */
bool e200_app_start(const char *path);
bool e200_app_step(void);
void e200_app_stop(void);

/* Between steps: the conversion dictionary (e200_hal_dict_file), missing
 * at the start, may have arrived. Opens it and gives it to Japanese input.
 * Returns false when that has to wait because a conversion is open: ask
 * again later. */
bool e200_app_add_dict(void);

/* Between steps: writes down where every app is, unsaved text included, as
 * before deep standby, so that e200_app_stop and e200_app_start(NULL) go on
 * from there, on another display profile if need be. False if that failed. */
bool e200_app_save_session(void);

#ifdef __cplusplus
}
#endif

#endif
