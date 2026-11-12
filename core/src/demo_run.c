/* Demo main loop. Kept apart from demo_render.c so that programs which only
 * render (tests, screenshots) do not need a hardware layer. */
#include "e200/demo.h"

#define DEMO_MAX_W 1024
#define DEMO_MAX_H 768

static uint8_t fb_storage[(DEMO_MAX_W / 8) * DEMO_MAX_H];

int e200_demo_run(void)
{
    const e200_display_profile *profile = e200_hal_display_profile();
    e200_fb fb;
    if (!profile ||
        e200_fb_init(&fb, fb_storage, sizeof fb_storage, profile->width, profile->height) != 0)
        return 1;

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
    return 0;
}
