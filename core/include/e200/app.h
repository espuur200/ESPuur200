/* The editor application: one note on screen at a time, with the status
 * bar, key bar, key bindings and prompts around the editor engine, plus the
 * ways of moving between notes: links, history, a file browser and a quick
 * switcher. */
#ifndef E200_APP_H
#define E200_APP_H

#include <stdbool.h>

#include "e200/editor.h"
#include "e200/fb.h"
#include "e200/hal.h"
#include "e200/profile.h"
#include "e200/vault.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Messages must fit the 14 usable cells of the key bar's info field. */
#define E200_APP_MSG_MAX 15
#define E200_APP_HISTORY 32
#define E200_APP_INPUT_MAX 128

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

/* Open `path` (or untitled.md in the storage root when NULL) and run until
 * the user quits. Returns a process exit status. */
int e200_app_run(const char *path);

#ifdef __cplusplus
}
#endif

#endif
