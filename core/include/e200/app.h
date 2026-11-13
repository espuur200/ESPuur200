/* The editor application: one document on screen, with the status bar, key
 * bar, key bindings and prompts around the editor engine. */
#ifndef E200_APP_H
#define E200_APP_H

#include <stdbool.h>

#include "e200/editor.h"
#include "e200/fb.h"
#include "e200/hal.h"
#include "e200/profile.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Messages must fit the 14 usable cells of the key bar's info field. */
#define E200_APP_MSG_MAX 15

typedef enum {
    E200_APP_EDIT,
    E200_APP_CONFIRM_QUIT /* unsaved changes: waiting for Y, N or Esc */
} e200_app_mode;

typedef struct {
    e200_editor ed;
    e200_display_profile profile;
    int font_px;
    char path[512];
    char name[64]; /* file name shown in the status bar */
    char msg[E200_APP_MSG_MAX];
    e200_app_mode mode;
} e200_app;

/* Open `path`. A path that does not exist yet starts an empty document that
 * will be created on the first save. Returns false, with a short reason in
 * app->msg, if the file exists but cannot be read; the app must not be used
 * in that case. */
bool e200_app_open(e200_app *app, const e200_display_profile *profile, const char *path);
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
