#include "e200/host.h"

#include <string.h>

#include "e200/app.h"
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

void e200_host_show(e200_host *h, int index)
{
    if (index < 0 || index >= h->count || index == h->front) return;
    h->previous = h->front;
    h->front = index;
}

static e200_host_result send_key(e200_host *h, const e200_key_event *ev)
{
    return h->apps[h->front].app->key(h->apps[h->front].self, ev);
}

bool e200_host_handle_key(e200_host *h, const e200_key_event *ev)
{
    if (h->count == 0) return false;

    if (ev->key == E200_KEY_F10 && (ev->mods & E200_MOD_CTRL)) {
        if (h->count > 1) e200_host_show(h, (h->front + 1) % h->count);
        return true;
    }
    if (ev->key == E200_KEY_QUIT) e200_host_show(h, 0);

    switch (send_key(h, ev)) {
    case E200_HOST_STAY: return true;
    case E200_HOST_LEAVE: e200_host_show(h, h->previous); return true;
    case E200_HOST_EXIT: break;
    }
    if (h->front == 0) return false;
    /* An app behind the first one cannot end the program on its own: the
     * first one is asked, as for closing the window. */
    e200_key_event quit = {E200_KEY_QUIT, 0, 0};
    e200_host_show(h, 0);
    return send_key(h, &quit) != E200_HOST_EXIT;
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

const e200_host_app e200_editor_host_app = {
    "Notes", editor_key, editor_render, editor_tick, editor_wants_tick, editor_checkpoint,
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

const e200_host_app e200_term_host_app = {
    "Terminal", term_key, term_render, term_tick, term_wants_tick, NULL,
};
