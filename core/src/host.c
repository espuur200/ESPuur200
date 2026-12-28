#include "e200/host.h"

#include <stdio.h>
#include <string.h>

#include "e200/app.h"
#include "e200/dialog.h"
#include "e200/safefile.h"
#include "e200/term_app.h"
#include "e200/vault.h"

bool e200_tryout;

void e200_host_init(e200_host *h)
{
    memset(h, 0, sizeof *h);
    h->home = -1;
}

int e200_host_add(e200_host *h, const e200_host_app *app, void *self)
{
    if (!app || h->count >= E200_HOST_MAX_APPS) return -1;
    int i = h->count++;
    h->apps[i].app = app;
    h->apps[i].self = self;
    h->apps[i].open = true;
    h->recent[i] = i; /* used last: in the order added, the first in front */
    if (app->home && h->home < 0) h->home = i;
    return i;
}

#define FRONT_MAGIC "esp200-front 1"

static bool asking(const e200_host *h, int i)
{
    return h->apps[i].app->asking && h->apps[i].app->asking(h->apps[i].self);
}

static void write_front(const e200_host *h)
{
    if (!h->front_file) return;
    FILE *f = e200_safe_begin(h->front_file);
    if (!f) return;
    /* A convenience: when it cannot be written, the device comes back to
     * the app that was in front before, which is no harm. */
    bool ok = fprintf(f, FRONT_MAGIC "\n%s\n", h->apps[h->front].app->name) > 0;
    e200_safe_finish(f, h->front_file, ok);
}

/* Bring app `index` to the front; `keep` writes it to the front file. */
static void bring(e200_host *h, int index, bool keep)
{
    if (index < 0 || index >= h->count || index == h->front) return;
    h->previous = h->front;
    h->front = index;
    /* To the head of the apps used last. */
    int at = 0;
    while (at < h->count && h->recent[at] != index) at++;
    for (; at > 0; at--) h->recent[at] = h->recent[at - 1];
    h->recent[0] = index;
    if (keep) write_front(h);
    if (h->apps[index].app->shown) h->apps[index].app->shown(h->apps[index].self);
}

void e200_host_show(e200_host *h, int index)
{
    bring(h, index, true);
}

void e200_host_open(e200_host *h, int index)
{
    if (index < 0 || index >= h->count) return;
    if (!h->apps[index].open) {
        h->apps[index].open = true;
        if (h->apps[index].app->reopen) h->apps[index].app->reopen(h->apps[index].self);
    }
    bring(h, index, true);
}

bool e200_host_open_file(e200_host *h, const char *path)
{
    for (int i = 0; i < h->count; i++) {
        const e200_host_app *app = h->apps[i].app;
        if (!app->open_file) continue;
        if (!h->apps[i].open) {
            h->apps[i].open = true;
            if (app->reopen) app->reopen(h->apps[i].self);
        }
        if (!app->open_file(h->apps[i].self, path)) return false;
        bring(h, i, true);
        return true;
    }
    return false;
}

static bool is_capture(const e200_host *h, int i)
{
    return h->apps[i].app->capture != NULL;
}

int e200_host_listed(const e200_host *h, int out[E200_HOST_MAX_APPS])
{
    int n = 0;
    for (int i = 0; i < h->count; i++)
        if (!h->apps[i].app->home && !is_capture(h, i)) out[n++] = i;
    return n;
}

/* The open app used last other than the one in front, the launcher and the
 * capture box, or -1. */
static int last_used(const e200_host *h)
{
    for (int k = 0; k < h->count; k++) {
        int i = h->recent[k];
        if (i != h->front && i != h->home && !is_capture(h, i) && h->apps[i].open) return i;
    }
    return -1;
}

/* The capture key: the box over the app in front, told what that app
 * showed. It is not put among the apps used last nor in the front file. */
/* What the app in front shows, for a capture over it. */
static void front_where(const e200_host *h, char *where, size_t cap)
{
    const e200_host_app *from = h->apps[h->front].app;
    where[0] = '\0';
    if (from->where && !from->where(h->apps[h->front].self, where, cap)) where[0] = '\0';
}

static void record_key(e200_host *h, bool on)
{
    if (h->closing && on) return;
    for (int i = 0; i < h->count; i++) {
        if (!h->apps[i].app->record) continue;
        char where[E200_PATH_MAX + 16];
        front_where(h, where, sizeof where);
        h->apps[i].app->record(h->apps[i].self, on, h->apps[h->front].app->name, where);
        return;
    }
}

static void memo_key(e200_host *h)
{
    if (h->closing) return;
    for (int i = 0; i < h->count; i++) {
        if (!h->apps[i].app->memo) continue;
        char where[E200_PATH_MAX + 16];
        front_where(h, where, sizeof where);
        h->apps[i].app->memo(h->apps[i].self, h->apps[h->front].app->name, where);
        return;
    }
}

static void start_capture(e200_host *h)
{
    int c = -1;
    for (int i = 0; i < h->count && c < 0; i++)
        if (is_capture(h, i)) c = i;
    if (c < 0 || c == h->front || h->closing) return;
    const e200_host_app *from = h->apps[h->front].app;
    char where[E200_PATH_MAX + 16];
    front_where(h, where, sizeof where);
    h->apps[c].open = true;
    h->apps[c].app->capture(h->apps[c].self, from->name, where);
    h->previous = h->front;
    h->front = c;
    if (h->apps[c].app->shown) h->apps[c].app->shown(h->apps[c].self);
}

void e200_host_set_front_file(e200_host *h, const char *file)
{
    h->front_file = file;
}

bool e200_host_resume(e200_host *h)
{
    if (!h->front_file || !e200_safe_recover(h->front_file)) return false;
    FILE *f = fopen(h->front_file, "rb");
    if (!f) return false;
    char magic[32], name[32];
    bool ok = fgets(magic, sizeof magic, f) && fgets(name, sizeof name, f);
    fclose(f);
    if (!ok || strcmp(magic, FRONT_MAGIC "\n") != 0) return false;
    name[strcspn(name, "\n")] = '\0';
    for (int i = 0; i < h->count; i++) {
        if (strcmp(h->apps[i].app->name, name) == 0 && i != h->front) {
            bring(h, i, false);
            return true;
        }
    }
    return false;
}

static e200_host_result send_key(e200_host *h, const e200_key_event *ev)
{
    return h->apps[h->front].app->key(h->apps[h->front].self, ev);
}

/* The app in front is done: closed, and the launcher shown. */
static void close_front(e200_host *h)
{
    h->apps[h->front].open = false;
    bring(h, h->home, true);
}

void e200_host_close(e200_host *h, int index)
{
    if (index < 0 || index >= h->count || index == h->home || !h->apps[index].open) return;
    int back = h->front;
    bring(h, index, false);
    static const e200_key_event quit = {E200_KEY_QUIT, 0, 0};
    if (send_key(h, &quit) == E200_HOST_EXIT) {
        h->apps[index].open = false;
        bring(h, back, false);
    } else if (!asking(h, index)) {
        bring(h, back, false); /* it would not close */
    }
}

static void stop_closing(e200_host *h)
{
    h->closing = false;
    h->agreed = 0;
}

/* Ask every open app that has not agreed yet, first to last. Returns false
 * when all have agreed and the program should end. */
static bool go_on_closing(e200_host *h)
{
    h->closing = true;
    static const e200_key_event quit = {E200_KEY_QUIT, 0, 0};
    for (int i = 0; i < h->count; i++) {
        if ((h->agreed & (1u << i)) || !h->apps[i].open) continue;
        bring(h, i, false);
        if (send_key(h, &quit) == E200_HOST_EXIT) {
            h->agreed |= 1u << i;
            continue;
        }
        if (!asking(h, i)) stop_closing(h); /* it would not close */
        return true;                        /* it asks; its answer decides */
    }
    return false;
}

/* The keys the host keeps. Returns true if `ev` was one. */
static bool host_key(e200_host *h, const e200_key_event *ev)
{
    if (ev->key == E200_KEY_CAPTURE && !is_capture(h, h->front)) {
        start_capture(h);
        return true;
    }
    if (ev->key == E200_KEY_MEMO) {
        memo_key(h);
        return true;
    }
    if (ev->key == E200_KEY_REC_ON || ev->key == E200_KEY_REC_OFF) {
        record_key(h, ev->key == E200_KEY_REC_ON);
        return true;
    }
    if (asking(h, h->front)) return false;
    if (ev->key == E200_KEY_F10 && (ev->mods & E200_MOD_CTRL)) {
        int i = last_used(h);
        if (i >= 0) bring(h, i, true);
        return true;
    }
    if (ev->key == E200_KEY_APPS) {
        if (h->home < 0) return true;
        if (h->front != h->home) {
            bring(h, h->home, true);
        } else {
            int i = last_used(h);
            if (i >= 0) bring(h, i, true);
        }
        return true;
    }
    if (ev->key >= E200_KEY_APP1 && ev->key <= E200_KEY_APP7) {
        int listed[E200_HOST_MAX_APPS];
        int all = e200_host_listed(h, listed), n = 0;
        for (int j = 0; j < all; j++)
            if (!h->apps[listed[j]].app->no_app_key) listed[n++] = listed[j];
        int k = (int)(ev->key - E200_KEY_APP1);
        if (k < n) {
            e200_host_open(h, listed[k]);
            return true;
        }
        for (int i = 0; i < h->count; i++) {
            const e200_host_app *a = h->apps[i].app;
            if (a->app_key && a->app_key(h->apps[i].self, k + 1)) {
                e200_host_open(h, i);
                break;
            }
        }
        return true;
    }
    return false;
}

/* A touch above this pixel row opens the menu bar (a finger lands lower than
 * the bar's text). */
#define POINTER_MENU_Y 40

bool e200_host_handle_key(e200_host *h, const e200_key_event *ev)
{
    if (h->count == 0) return false;
    if (ev->key == E200_KEY_POINTER && e200_menu_touch_targets() == 0 &&
        e200_dialog_touch_targets() == 0) {
        /* No menu bar showing: a touch on the top rows opens it. */
        if ((int)(ev->ch >> 16) >= POINTER_MENU_Y) return true;
        const e200_key_event menu = {E200_KEY_MENU, 0, 0};
        return e200_host_handle_key(h, &menu);
    }
    if (host_key(h, ev)) return true;
    if (ev->key == E200_KEY_QUIT && !h->closing) {
        h->agreed = 0;
        return go_on_closing(h);
    }

    switch (send_key(h, ev)) {
    case E200_HOST_EXIT:
        if (!h->closing && h->home >= 0 && h->front != h->home) {
            close_front(h);
            return true;
        }
        h->agreed |= 1u << h->front;
        return go_on_closing(h);
    case E200_HOST_LEAVE: {
        if (h->closing) stop_closing(h);
        /* Back to the app before, or if it was closed since, the one used
         * last. */
        int to = h->apps[h->previous].open ? h->previous : last_used(h);
        if (to >= 0) bring(h, to, true);
        return true;
    }
    case E200_HOST_STAY:
        /* A question about closing was answered no. */
        if (h->closing && !asking(h, h->front)) stop_closing(h);
        return true;
    }
    return true;
}

void e200_host_render(e200_host *h, e200_fb *fb)
{
    if (h->count == 0) return;
    e200_menu_frame();
    e200_dialog_frame();
    h->apps[h->front].app->render(h->apps[h->front].self, fb);
    for (int i = 0; i < h->count; i++)
        if (h->apps[i].app->overlay) h->apps[i].app->overlay(h->apps[i].self, fb);
}

bool e200_host_tick(e200_host *h, uint64_t now_ms, bool online)
{
    bool redraw = false;
    int front = h->front;
    for (int i = 0; i < h->count; i++) {
        bool r = h->apps[i].app->tick(h->apps[i].self, now_ms, online);
        if (i == h->front || (r && h->apps[i].app->overlay)) redraw = redraw || r;
    }
    /* An app's tick can bring another to the front (Filer opening a note
     * from the server in the editor): that one is drawn whole. */
    return redraw || h->front != front;
}

bool e200_host_wants_tick(const e200_host *h)
{
    for (int i = 0; i < h->count; i++)
        if (h->apps[i].app->wants_tick(h->apps[i].self)) return true;
    return false;
}

bool e200_host_checkpoint(e200_host *h)
{
    bool ok = true;
    for (int i = 0; i < h->count; i++)
        if (h->apps[i].app->checkpoint && !h->apps[i].app->checkpoint(h->apps[i].self))
            ok = false;
    return ok;
}

/* ---- The editor and the terminal ---------------------------------------- */

static e200_host_result editor_key(void *self, const e200_key_event *ev)
{
    return e200_app_handle_key(self, ev) ? E200_HOST_STAY : E200_HOST_EXIT;
}

static void editor_render(void *self, e200_fb *fb)
{
    e200_app_render(self, fb);
}

static bool editor_tick(void *self, uint64_t now_ms, bool online)
{
    return e200_app_tick(self, now_ms, online);
}

static bool editor_wants_tick(const void *self)
{
    return e200_app_wants_tick(self);
}

static bool editor_checkpoint(void *self)
{
    return e200_app_checkpoint(self);
}

static bool editor_asking(const void *self)
{
    const e200_app *app = self;
    return app->mode == E200_APP_CONFIRM_QUIT || app->mode == E200_APP_CONFIRM_CREATE;
}

static void editor_reopen(void *self)
{
    e200_app_reopen(self);
}

static bool editor_open_file(void *self, const char *path)
{
    return e200_app_open_file(self, path);
}

/* Fn+5 (App5): the conversation beside the note. */
static bool editor_app_key(void *self, int n)
{
    if (n != 5) return false;
    e200_app_show_chat(self);
    return true;
}

/* The note, relative to the vault, and the cursor's line. */
static bool editor_where(const void *self, char *out, size_t cap)
{
    const e200_app *app = self;
    if (!app->path[0]) return false;
    const char *rel = e200_path_inside(app->root, app->path);
    if (!rel) rel = app->path;
    while (*rel == '/') rel++;
    size_t line = 1 + e200_buf_count(&app->ed.buf, 0, app->ed.cursor, '\n');
    int n = snprintf(out, cap, "%s:%zu", rel, line);
    return n > 0 && (size_t)n < cap;
}

static const uint8_t notes_icon[E200_HOST_ICON_PX * 4] = {
    0x00, 0x00, 0x00, 0x00, 0x04, 0x44, 0x44, 0x00,
    0x0A, 0xAA, 0xAA, 0x00, 0x3F, 0xFF, 0xFF, 0xF0,
    0x24, 0x44, 0x44, 0x10, 0x20, 0x00, 0x00, 0x10,
    0x20, 0x00, 0x00, 0x10, 0x27, 0xFF, 0xFE, 0x10,
    0x20, 0x00, 0x00, 0x10, 0x20, 0x00, 0x00, 0x13,
    0x27, 0xFF, 0xF8, 0x27, 0x20, 0x00, 0x00, 0x0F,
    0x27, 0xFF, 0xE0, 0x3C, 0x20, 0x00, 0x00, 0x78,
    0x27, 0xFF, 0xFC, 0xF0, 0x20, 0x00, 0x01, 0xE0,
    0x27, 0xFF, 0xF3, 0xC0, 0x20, 0x00, 0x07, 0xC0,
    0x27, 0xFF, 0xC7, 0x80, 0x20, 0x00, 0x07, 0x00,
    0x27, 0xFF, 0x04, 0x00, 0x20, 0x00, 0x00, 0x10,
    0x27, 0xFF, 0xFC, 0x10, 0x20, 0x00, 0x00, 0x10,
    0x27, 0xFF, 0xC0, 0x10, 0x20, 0x00, 0x00, 0x10,
    0x20, 0x00, 0x00, 0xF0, 0x20, 0x00, 0x00, 0x90,
    0x20, 0x00, 0x00, 0xA0, 0x20, 0x00, 0x00, 0xC0,
    0x3F, 0xFF, 0xFF, 0xC0, 0x00, 0x00, 0x00, 0x00,
};

const e200_host_app e200_editor_host_app = {
    .name = "Notes",
    .key = editor_key,
    .render = editor_render,
    .tick = editor_tick,
    .wants_tick = editor_wants_tick,
    .checkpoint = editor_checkpoint,
    .asking = editor_asking,
    .reopen = editor_reopen,
    .icon = notes_icon,
    .open_file = editor_open_file,
    .where = editor_where,
    .app_key = editor_app_key,
};

static e200_host_result term_key(void *self, const e200_key_event *ev)
{
    switch (e200_term_app_handle_key(self, ev)) {
    case E200_TERM_APP_LEAVE: return E200_HOST_LEAVE;
    case E200_TERM_APP_QUIT: return E200_HOST_EXIT;
    default: return E200_HOST_STAY;
    }
}

static void term_render(void *self, e200_fb *fb)
{
    e200_term_app_render(self, fb);
}

static bool term_tick(void *self, uint64_t now_ms, bool online)
{
    (void)now_ms;
    (void)online;
    return e200_term_app_tick(self);
}

static bool term_wants_tick(const void *self)
{
    return e200_term_app_wants_tick(self);
}

static bool term_asking(const void *self)
{
    return ((const e200_term_app *)self)->ask_end;
}

static void term_reopen(void *self)
{
    e200_term_app_reopen(self);
}

static const uint8_t term_icon[E200_HOST_ICON_PX * 4] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x7F, 0xFF, 0xFF, 0xFE, 0x40, 0x00, 0x00, 0x02,
    0x5F, 0xFF, 0xFF, 0xFA, 0x50, 0x00, 0x00, 0x0A,
    0x54, 0x00, 0x00, 0x0A, 0x52, 0x00, 0x00, 0x0A,
    0x51, 0x00, 0x00, 0x0A, 0x50, 0x80, 0x00, 0x0A,
    0x51, 0x00, 0x00, 0x0A, 0x52, 0x00, 0x00, 0x0A,
    0x54, 0x00, 0x00, 0x0A, 0x50, 0x00, 0x00, 0x0A,
    0x50, 0x07, 0xF0, 0x0A, 0x50, 0x00, 0x00, 0x0A,
    0x50, 0x00, 0x00, 0x0A, 0x50, 0x00, 0x00, 0x0A,
    0x50, 0x00, 0x00, 0x0A, 0x5F, 0xFF, 0xFF, 0xFA,
    0x40, 0x00, 0x00, 0x02, 0x40, 0x00, 0x01, 0xE2,
    0x40, 0x00, 0x00, 0x02, 0x7F, 0xFF, 0xFF, 0xFE,
    0x00, 0x10, 0x10, 0x00, 0x00, 0x10, 0x10, 0x00,
    0x01, 0xFF, 0xFF, 0x00, 0x02, 0x00, 0x00, 0x80,
    0x04, 0x00, 0x00, 0x40, 0x0F, 0xFF, 0xFF, 0xE0,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const e200_host_app e200_term_host_app = {
    .name = "Terminal",
    .key = term_key,
    .render = term_render,
    .tick = term_tick,
    .wants_tick = term_wants_tick,
    .asking = term_asking,
    .reopen = term_reopen,
    .icon = term_icon,
};
