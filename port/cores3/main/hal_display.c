/* Display. A stub until step 13c brings up the ILI9342C: it reports the
 * 320x240 panel and logs what each flush would send. */
#include "esp_log.h"

#include "e200/hal.h"
#include "port.h"

static const char *TAG = "display";

const e200_display_profile *e200_hal_display_profile(void)
{
    return e200_profile_find("320x240");
}

void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty)
{
    static bool first = true;

    /* Count the ink pixels in the changed part, so that the log shows
     * something was drawn. */
    unsigned ink = 0;
    for (int y = dirty.y; y < dirty.y + dirty.h; y++) {
        const uint8_t *row = fb->bits + (size_t)y * fb->stride;
        for (int x = dirty.x; x < dirty.x + dirty.w; x++)
            ink += (row[x >> 3] >> (7 - (x & 7))) & 1u;
    }
    ESP_LOGI(TAG, "flush %dx%d at %d,%d: %u ink pixels", dirty.w, dirty.h, dirty.x, dirty.y,
             ink);
    if (first) {
        port_report_memory("first flush");
        first = false;
    }
}
