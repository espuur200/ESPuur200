/* The app host: the apps behind one interface, which one is in front, and
 * the keys every app shares.
 *
 * Each app is a table of functions (e200_host_app) and a pointer to its own
 * state. The host sends keys and drawing to the app in front, and lets time
 * pass for every app, so that one behind (a terminal session) is never left
 * waiting. The keys it keeps for itself:
 *
 *   Ctrl+F10   the next app, and back again (until there is a launcher);
 *              not while the app in front asks a question
 *   Quit       (closing the window) closes the program as below
 *
 * Closing: when the window is closed, or an app says the program should
 * end (the editor's F8), every app that has not agreed yet is brought to
 * the front in turn and given the Quit key. An app with nothing to lose
 * agrees at once (E200_HOST_EXIT); one with something to lose asks first
 * (the editor about saving, the terminal about ending its session) and
 * agrees or not by the answer. The program ends once all have agreed. If a
 * question is answered no, the program goes on with that app in front.
 *
 * The app in front can be kept in a file (e200_host_set_front_file), so
 * that the device comes back to it after a restart or deep standby.
 *
 * Like the apps, it needs no hardware layer. */
#ifndef E200_HOST_H
#define E200_HOST_H

#include <stdbool.h>
#include <stdint.h>

#include "e200/fb.h"
#include "e200/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define E200_HOST_MAX_APPS 4

typedef enum {
    E200_HOST_STAY,  /* the key was dealt with */
    E200_HOST_LEAVE, /* the app is done for now: show the one before it */
    E200_HOST_EXIT   /* the program should end */
} e200_host_result;

typedef struct {
    const char *name;
    e200_host_result (*key)(void *self, const e200_key_event *ev);
    /* Draw the whole screen. */
    void (*render)(void *self, e200_fb *fb);
    /* Let time pass; true if the app's screen needs to be drawn again. */
    bool (*tick)(void *self, uint64_t now_ms, bool online);
    /* True while the app wants ticks often. */
    bool (*wants_tick)(const void *self);
    /* Keep what must outlive the power going (deep standby). False if it
     * could not be kept. NULL for an app with nothing to keep. */
    bool (*checkpoint)(void *self);
    /* True while the app waits for the answer to a question; the host
     * keeps it in front until it is answered. */
    bool (*asking)(const void *self);
} e200_host_app;

typedef struct {
    struct {
        const e200_host_app *app;
        void *self;
    } apps[E200_HOST_MAX_APPS];
    int count;
    int front;    /* the app keys and drawing go to */
    int previous; /* where E200_HOST_LEAVE goes back to */
    bool closing;    /* the program is closing: apps are being asked */
    unsigned agreed; /* while closing, a bit for each app that agreed */
    const char *front_file; /* NULL when the app in front is not kept */
} e200_host;

void e200_host_init(e200_host *h);

/* Add an app; the first one added is in front. Returns its index, or -1
 * when there is no room. Neither app nor self is owned. */
int e200_host_add(e200_host *h, const e200_host_app *app, void *self);

/* Bring app `index` to the front, and keep its name in the front file. */
void e200_host_show(e200_host *h, int index);

/* Keep the name of the app in front in `file`, or nowhere when NULL; the
 * string must outlive the host. It is written each time another app comes
 * to the front, not while the program closes. */
void e200_host_set_front_file(e200_host *h, const char *file);

/* Bring back the app named in the front file, if it is one of the apps
 * added. Returns true if the app in front changed. */
bool e200_host_resume(e200_host *h);

/* Apply one key press. Returns false when the program should end. */
bool e200_host_handle_key(e200_host *h, const e200_key_event *ev);

/* Draw the app in front. */
void e200_host_render(e200_host *h, e200_fb *fb);

/* Let time pass for every app. Returns true if the screen needs to be
 * drawn again: the app in front asked for it. */
bool e200_host_tick(e200_host *h, uint64_t now_ms, bool online);

/* True while any app wants ticks often. */
bool e200_host_wants_tick(const e200_host *h);

/* Checkpoint every app. Returns false if any of them failed. */
bool e200_host_checkpoint(e200_host *h);

/* The editor and the terminal on the host: self is an e200_app or an
 * e200_term_app. */
extern const e200_host_app e200_editor_host_app;
extern const e200_host_app e200_term_host_app;

#ifdef __cplusplus
}
#endif

#endif
