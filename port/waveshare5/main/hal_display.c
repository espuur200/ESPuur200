/* Display: the 5 inch 800x480 RGB panel. A placeholder until W2
 * (docs/project_brief.md, "Step 13 on the Waveshare board"): it reports the
 * panel's profile, so the editor lays itself out for it, and drops every
 * flush. The editor runs typed from the console, unseen.
 *
 * In W2 the panel is driven through esp_lcd's RGB panel (16-bit RGB565,
 * PCLK G7, DE G5, VSYNC G3, HSYNC G46, 16 MHz) with the reset and the
 * backlight on the CH422G (board.c). */
#include <stdio.h>

#include "esp_log.h"

#include "e200/hal.h"
#include "board.h"
#include "port.h"

static const char *TAG = "display";

const e200_display_profile *e200_hal_display_profile(void)
{
    return e200_profile_find("800x480");
}

esp_err_t port_display_init(void)
{
    ESP_LOGW(TAG, "no panel driver yet: the screen stays dark");
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t port_display_sleep(bool sleep)
{
    return port_backlight_on(!sleep);
}

void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty)
{
    (void)fb;
    (void)dirty;
}

/* The backlight is on or off; there are no levels to step through. */
int e200_hal_brightness(int delta)
{
    (void)delta;
    return -1;
}

void port_trace_key(const char *name, int64_t arrived_us)
{
    (void)name;
    (void)arrived_us;
}

/* The format is in the CoreS3-SE's hal_display.c. */
void port_display_dump(void)
{
    printf("\n[e200-screen none: no panel driver yet]\n");
    fflush(stdout);
}
