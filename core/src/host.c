#include "e200/host.h"

#include <stdio.h>
#include <string.h>

#include "e200/app.h"
#include "e200/safefile.h"
#include "e200/term_app.h"

void e200_host_init(e200_host *h)
{
    memset(h, 0, sizeof *h);
}

int e200_host_add(e200_host *h, const e200_host_app *app, void *self)
{
    if (!app || h->count >= E200_HOST_MAX_APPS) return -1;
    h->apps[h->count].app = app;
    h->apps[h->count].self = self;
    return h->count++;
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
    if (keep) write_front(h);
}

void e200_host_show(e200_host *h, int index)
{
    bring(h, index, true);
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

static void stop_closing(e200_host *h)
{
    h->closing = false;
    h->agreed = 0;
}

/* Ask every app that has not agreed yet, first to last. Returns false when
 * all have agreed and the program should end. */
static bool go_on_closing(e200_host *h)
{
    h->closing = true;
    static const e200_key_event quit = {E200_KEY_QUIT, 0, 0};
    for (int i = 0; i < h->count; i++) {
        if (h->agreed & (1u << i)) continue;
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

bool e200_host_handle_key(e200_host *h, const e200_key_event *ev)
{
    if (h->count == 0) return false;

    if (ev->key == E200_KEY_F10 && (ev->mods & E200_MOD_CTRL) && !asking(h, h->front)) {
        if (h->count > 1) bring(h, (h->front + 1) % h->count, true);
        return true;
    }
    if (ev->key == E200_KEY_QUIT && !h->closing) {
        h->agreed = 0;
        return go_on_closing(h);
    }

    switch (send_key(h, ev)) {
    case E200_HOST_EXIT:
        h->agreed |= 1u << h->front;
        return go_on_closing(h);
    case E200_HOST_LEAVE:
        if (h->closing) stop_closing(h);
        bring(h, h->previous, true);
        return true;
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
    h->apps[h->front].app->render(h->apps[h->front].self, fb);
}

bool e200_host_tick(e200_host *h, uint64_t now_ms, bool online)
{
    bool redraw = false;
    for (int i = 0; i < h->count; i++) {
        bool r = h->apps[i].app->tick(h->apps[i].self, now_ms, online);
        if (i == h->front) redraw = r;
    }
    return redraw;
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

const e200_host_app e200_editor_host_app = {
    "Notes",           editor_key,        editor_render, editor_tick,
    editor_wants_tick, editor_checkpoint, editor_asking,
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

const e200_host_app e200_term_host_app = {
    "Terminal", term_key, term_render, term_tick, term_wants_tick, NULL, term_asking,
};
