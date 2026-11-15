/* ESP200 on the M5Stack CoreS3-SE.
 *
 * Step 13b: the core runs against stub hardware functions. The demo screen
 * is drawn into the framebuffer and the flush is logged instead of shown;
 * the display (13c), keys (13d) and storage (13e) follow. */
#include <stdio.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "e200/demo.h"
#include "port.h"

static const char *TAG = "esp200";

void port_report_memory(const char *when)
{
    ESP_LOGI(TAG,
             "%s: internal free %u min %u largest %u; psram free %u of %u; stack margin %u",
             when, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM),
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

void app_main(void)
{
    port_report_memory("start");
    int status = e200_demo_run();
    ESP_LOGW(TAG, "the demo ended with status %d", status);
}
