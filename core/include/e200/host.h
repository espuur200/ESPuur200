/* The app host: the apps behind one interface, which one is in front, and
 * the keys every app shares.
 *
 * Each app is a table of functions (e200_host_app) and a pointer to its own
 * state. The host sends keys and drawing to the app in front, and lets time
 * pass for every app, so that one behind (a terminal session) is never left
 * waiting. One app may be the home app, the launcher (launcher.h), after
 * the HP 200LX's Application Manager; the others are listed there in the
 * order they were added, and that order numbers the app keys.
 *
 * The keys the host keeps, except while the app in front asks a question:
 *
 *   Apps       (the 200LX's "&...") the launcher; from the launcher, back
 *              to the app used last
 *   App1-App7  the first to seventh app listed, opened if it was closed,
 *              counting only apps with an app key (`no_app_key`); a key
 *              past them goes to the first app that takes it (`app_key`:
 *              Notes takes App5 for its conversation)
 *   Ctrl+F10   the app used last, other than the launcher
 *   Capture    the capture box (capture_app.h) over whatever is in front,
 *              also while that app asks a question; in the box, the key
 *              goes to it (it ends the capture)
 *   Memo       a voice memo starts or stops (capture_app.h), whatever is
 *              in front, which stays in front; a bookmark while a long
 *              recording runs
 *   RecOn, RecOff  a long recording starts, stops (the slide switch)
 *   Quit       (closing the window) closes the program as below
 *
 * An app is open or closed. Every app starts open. When an app says it is
 * done (E200_HOST_EXIT: the editor's F8 after its question), it is closed
 * and the launcher comes to the front; opening it again calls its `reopen`.
 * Without a launcher, an app's Exit closes the program instead.
 *
 * Closing the program: when the window is closed, every open app that has
 * not agreed yet is brought to the front in turn and given the Quit key.
 * An app with nothing to lose agrees at once (E200_HOST_EXIT); one with
 * something to lose asks first (the editor about saving, the terminal about
 * ending its session) and agrees or not by the answer. The program ends
 * once all have agreed. If a question is answered no, the program goes on
 * with that app in front.
 *
 * The app in front can be kept in a file (e200_host_set_front_file), so
 * that the device comes back to it after a restart or deep standby.
 *
 * The capture box is an app with a `capture` function. It comes over the
 * app in front and goes back to it when done (E200_HOST_LEAVE), and is
 * otherwise out of the way: not listed in the launcher, never the app used
 * last, never kept in the front file.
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

#define E200_HOST_MAX_APPS 8 /* the launcher and seven apps */

/* Size of an app's icon in the launcher, in pixels. */
#define E200_HOST_ICON_PX 32

typedef enum {
    E200_HOST_STAY,  /* the key was dealt with */
    E200_HOST_LEAVE, /* the app is done for now: show the one before it */
    E200_HOST_EXIT   /* the app is done: close it */
} e200_host_result;

typedef struct {
    /* Its name in the launcher; the first letter starts it from there. */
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
    /* Start again after it was closed. NULL for nothing to do. */
    void (*reopen)(void *self);
    /* Its icon: E200_HOST_ICON_PX rows of as many pixels, each row 4 bytes,
     * the leftmost pixel the top bit of the first byte. NULL for none. */
    const uint8_t *icon;
    /* Open the file at `path` (the editor: a note). False, with nothing
     * changed, if it cannot. NULL for an app that opens no files. */
    bool (*open_file)(void *self, const char *path);
    /* It has come to the front (Filer reads its directories again). NULL
     * for nothing to do. */
    void (*shown)(void *self);
    /* The launcher: not listed, and where a closed app goes. */
    bool home;
    /* What it shows, for a capture made over it: a short text such as a
     * note and its line ("ideas/esp200.md:12"). False for nothing to say.
     * NULL for none. */
    bool (*where)(const void *self, char *out, size_t cap);
    /* The capture box only: a capture starts over the app named `app`,
     * which showed `where` ("" for nothing); it comes to the front next.
     * NULL for every other app. */
    void (*capture)(void *self, const char *app, const char *where);
    /* The capture box only: the memo key over the app named `app`, which
     * showed `where`; it stays in front. */
    void (*memo)(void *self, const char *app, const char *where);
    /* The capture box only: a long recording on (true) or off, over the
     * app named `app`, which showed `where`; it stays in front. */
    void (*record)(void *self, bool on, const char *app, const char *where);
    /* Drawn over whatever app is in front, after it (the recording
     * badge); its tick returning true draws the screen again. NULL for
     * none. */
    void (*overlay)(void *self, e200_fb *fb);
    /* An app key (1-7) that no listed app has: true if this app takes it,
     * having made ready what it shows for it; it then comes to the front.
     * NULL for none. */
    bool (*app_key)(void *self, int n);
    /* Listed in the launcher but given no app key: the app keys number the
     * other apps listed (Setup, so that Fn+5 stays the conversation). */
    bool no_app_key;
} e200_host_app;

typedef struct {
    struct {
        const e200_host_app *app;
        void *self;
        bool open;
    } apps[E200_HOST_MAX_APPS];
    int count;
    int front;    /* the app keys and drawing go to */
    int previous; /* where E200_HOST_LEAVE goes back to */
    int home;     /* the launcher, or -1 */
    int recent[E200_HOST_MAX_APPS]; /* the apps, the one used last first */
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

/* Open app `index`: reopen it if it was closed, and bring it to the
 * front. */
void e200_host_open(e200_host *h, int index);

/* Open `path` in the first app that opens files (the editor), opening
 * that app if it was closed, and bring it to the front. False if no app
 * could open it; the app in front stays. */
bool e200_host_open_file(e200_host *h, const char *path);

/* Close app `index` as F6 in the launcher does: it gets the Quit key and,
 * if it agrees, is closed and the launcher stays in front; if it asks a
 * question, it comes to the front to have it answered. */
void e200_host_close(e200_host *h, int index);

/* The apps the launcher lists, in order: writes up to E200_HOST_MAX_APPS
 * indexes to `out` and returns how many. */
int e200_host_listed(const e200_host *h, int out[E200_HOST_MAX_APPS]);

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

/* Set, before the start, where the program is tried out away from a device
 * (the web demo): with no network and no microphone, the terminal, the
 * conversation and recordings say that they need the device, rather than
 * what is missing. */
extern bool e200_tryout;

/* The editor and the terminal on the host: self is an e200_app or an
 * e200_term_app. The launcher's is in launcher.h, the calculator's in
 * calc_app.h, Filer's in filer_app.h. */
extern const e200_host_app e200_editor_host_app;
extern const e200_host_app e200_term_host_app;

#ifdef __cplusplus
}
#endif

#endif
