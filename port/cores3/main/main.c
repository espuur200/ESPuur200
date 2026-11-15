/* ESP200 on the M5Stack CoreS3-SE.
 *
 * Step 13c: the PMIC and the I/O expander are set up and the demo screen
 * appears on the LCD. Keys (13d) and storage (13e) are still stubs. */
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
    esp_err_t err = port_board_init();
    if (err == ESP_OK) err = port_display_init();
    if (err != ESP_OK)
        ESP_LOGE(TAG, "display start-up failed (%s); running without it", esp_err_to_name(err));
    int status = e200_demo_run();
    ESP_LOGW(TAG, "the demo ended with status %d", status);
}
