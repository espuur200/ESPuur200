/* Demo screen used to try display profiles and fonts. It will be replaced
 * by the real apps; until then it exercises the whole path from key press
 * to pixels. */
#ifndef E200_DEMO_H
#define E200_DEMO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "e200/fb.h"
#include "e200/hal.h"
#include "e200/profile.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int font_px;          /* 8, 10, 12, 14 or 16 */
    char typed[256];      /* UTF-8 text typed so far, NUL-terminated */
    size_t typed_len;
    bool have_last_key;
    e200_key_event last_key;
} e200_demo_state;

void e200_demo_state_init(e200_demo_state *st, const e200_display_profile *profile);

/* Apply one key press. Returns false when the demo should exit. */
bool e200_demo_handle_key(e200_demo_state *st, const e200_key_event *ev);

/* Draw the whole screen. Pure: depends only on its arguments. */
void e200_demo_render(e200_fb *fb, const e200_display_profile *profile,
                      const e200_demo_state *st);

/* Run the demo against the hardware layer until the user quits. Returns a
 * process exit status. */
int e200_demo_run(void);

/* Write the framebuffer as a binary PBM (P4) image, in black and white
 * (e200_fb_mono_row). Returns 0 on success. */
int e200_fb_write_pbm(const e200_fb *fb, FILE *out);

#ifdef __cplusplus
}
#endif

#endif
