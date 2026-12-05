/* Tab5 display bring-up: a test pattern with a mark in each corner, an "F"
 * and a frame, so that a turned or mirrored picture shows. */
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "hal_display.h"

static void rect(int x0, int y0, int w, int h)
{
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++) tab5_display_put(x, y, 1);
}

void app_main(void)
{
    if (tab5_display_init() != ESP_OK) {
        ESP_LOGE("tab5", "display failed");
        return;
    }
    const int W = TAB5_LOGICAL_W, H = TAB5_LOGICAL_H;
    rect(0, 0, W, 2); rect(0, H - 2, W, 2); rect(0, 0, 2, H); rect(W - 2, 0, 2, H);
    rect(4, 4, 40, 40);                      /* top left: big square */
    rect(W - 24, 4, 20, 20);                 /* top right: medium */
    rect(4, H - 12, 8, 8);                   /* bottom left: small */
    /* an F in the middle */
    rect(W / 2 - 40, H / 2 - 60, 16, 120); rect(W / 2 - 40, H / 2 - 60, 80, 16); rect(W / 2 - 40, H / 2 - 8, 56, 16);
    for (int x = 0; x < H; x++) tab5_display_put(x + 100, x, 1);  /* a diagonal */
    tab5_display_commit();
    ESP_LOGI("tab5", "pattern drawn");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        ESP_LOGI("tab5", "vsyncs %u", (unsigned)tab5_display_vsyncs());
    }
}
