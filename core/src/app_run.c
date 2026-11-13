/* Editor main loop. Kept apart from app_editor.c so that programs which
 * only render (tests, screenshots) do not need a hardware layer. */
#include <stdio.h>
#include <string.h>

#include "e200/app.h"

#define APP_MAX_W 1024
#define APP_MAX_H 768

static uint8_t fb_storage[(APP_MAX_W / 8) * APP_MAX_H];
static e200_app app;

int e200_app_run(const char *path)
{
    const e200_display_profile *profile = e200_hal_display_profile();
    e200_fb fb;
    if (!profile ||
        e200_fb_init(&fb, fb_storage, sizeof fb_storage, profile->width, profile->height) != 0)
        return 1;

    char fallback[512];
    if (!path) {
        int n = snprintf(fallback, sizeof fallback, "%s/untitled.md", e200_hal_storage_root());
        if (n < 0 || (size_t)n >= sizeof fallback) return 1;
        path = fallback;
    }
    if (!e200_app_open(&app, profile, path)) {
        fprintf(stderr, "%s: %s\n", path, app.msg);
        return 1;
    }

    e200_app_render(&app, &fb);
    e200_hal_display_flush(&fb, e200_fb_take_dirty(&fb));

    for (;;) {
        e200_key_event ev;
        if (!e200_hal_key_wait(&ev, 250)) continue;
        if (!e200_app_handle_key(&app, &ev)) break;
        e200_app_render(&app, &fb);
        e200_hal_display_flush(&fb, e200_fb_take_dirty(&fb));
    }
    e200_app_close(&app);
    return 0;
}
