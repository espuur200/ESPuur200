/* Demo main loop. Kept apart from demo_render.c so that programs which only
 * render (tests, screenshots) do not need a hardware layer. */
#include <stdlib.h>

#include "e200/demo.h"

int e200_demo_run(void)
{
    const e200_display_profile *profile = e200_hal_display_profile();
    if (!profile) return 1;
    /* The framebuffer is the panel's size, taken once for the whole run. */
    size_t need = e200_fb_storage_size(profile->width, profile->height);
    uint8_t *fb_storage = need ? malloc(need) : NULL;
    e200_fb fb;
    if (!fb_storage ||
        e200_fb_init(&fb, fb_storage, need, profile->width, profile->height) != 0) {
        free(fb_storage);
        return 1;
    }

    e200_demo_state st;
    e200_demo_state_init(&st, profile);

    e200_demo_render(&fb, profile, &st);
    e200_hal_display_flush(&fb, e200_fb_take_dirty(&fb));

    for (;;) {
        e200_key_event ev;
        if (!e200_hal_key_wait(&ev, 250)) continue;
        if (!e200_demo_handle_key(&st, &ev)) break;
        e200_demo_render(&fb, profile, &st);
        e200_hal_display_flush(&fb, e200_fb_take_dirty(&fb));
    }
    free(fb_storage);
    return 0;
}
