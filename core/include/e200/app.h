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

#include "e200/complete.h"
#include "e200/editor.h"
#include "e200/fb.h"
#include "e200/hal.h"
#include "e200/ime.h"
#include "e200/profile.h"
#include "e200/term_app.h"
#include "e200/vault.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Messages must fit the 14 usable cells of the key bar's info field. */
#define E200_APP_MSG_MAX 15
#define E200_APP_HISTORY 32
#define E200_APP_INPUT_MAX 128
/* Longest suggestion shown, in bytes. */
#define E200_APP_GHOST_MAX 400

typedef enum {
    E200_APP_EDIT,
    E200_APP_CONFIRM_QUIT,   /* unsaved changes: waiting for Y, N or Esc */
    E200_APP_CONFIRM_CREATE, /* a note or folder to be made: waiting for Y or N */
    E200_APP_BROWSER,        /* file browser */
    E200_APP_NEW_NAME,       /* file browser, typing the name of a new note */
    E200_APP_SWITCHER        /* quick switcher */
} e200_app_mode;

typedef struct {
    char *path;
    size_t cursor;
} e200_nav_entry;

typedef struct {
    e200_nav_entry items[E200_APP_HISTORY];
    int count;
} e200_nav_stack;

typedef struct {
    e200_editor ed;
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
    char input[E200_APP_INPUT_MAX];
    size_t input_len;

    /* Completion. The ghost is a suggestion shown after the cursor; it is
     * not part of the text until it is accepted. */
    e200_complete *ai;  /* NULL when completion is not set up; not owned */
    bool ai_on;         /* the user's switch (F1) */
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

    /* The terminal, reached with F10. While it shows, keys, drawing and
     * ticks go to it. */
    e200_term_app *term; /* NULL when there is none; not owned */
    bool in_term;
} e200_app;

/* Open `path` with `root` as the vault folder. A path that does not exist
 * yet starts an empty note that is created on the first save. Returns
 * false, with a short reason in app->msg, if the file exists but cannot be
 * read; the app must not be used in that case. */
bool e200_app_open(e200_app *app, const e200_display_profile *profile, const char *root,
                   const char *path);
void e200_app_close(e200_app *app);

/* Apply one key press. Returns false when the app should exit. */
bool e200_app_handle_key(e200_app *app, const e200_key_event *ev);

/* Draw the whole screen. */
void e200_app_render(e200_app *app, e200_fb *fb);

/* Give the app a completion client, or NULL for none. The app does not own
 * it: free it after e200_app_close. delay_ms is the pause in typing before
 * a suggestion is asked for. */
void e200_app_set_completion(e200_app *app, e200_complete *client, int delay_ms);

/* Give the app a converter for Japanese input, or NULL for none. The app
 * does not own it: free it after e200_app_close. */
void e200_app_set_japanese(e200_app *app, e200_kkc *kkc);

/* Give the app a terminal for F10, or NULL for none. The app does not own
 * it: close it after e200_app_close. */
void e200_app_set_terminal(e200_app *app, e200_term_app *term);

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

/* Open `path` (or untitled.md in the storage root when NULL) and run until
 * the user quits. Returns a process exit status. */
int e200_app_run(const char *path);

#ifdef __cplusplus
}
#endif

#endif
