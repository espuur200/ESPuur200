/* ESP200 on the M5Stack CoreS3-SE.
 *
 * The editor runs on the LCD, typed from the serial console (13d), with
 * the notes on the SD card and the settings in flash (13e), and completion
 * over Wi-Fi (13f). */
#include <stdio.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "e200/app.h"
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
    /* Keys first: it moves the console's output onto the driver, and the
     * rest of start-up logs through it. */
    esp_err_t err = port_keys_init();
    if (err != ESP_OK) ESP_LOGE(TAG, "no keys (%s)", esp_err_to_name(err));
    port_report_memory("start");
    err = port_board_init();
    if (err == ESP_OK) err = port_display_init();
    if (err != ESP_OK)
        ESP_LOGE(TAG, "display start-up failed (%s); running without it", esp_err_to_name(err));
    port_storage_flash_mount();
    port_storage_sd_mount();
    port_report_memory("storage");
    /* Wi-Fi joins in the background; completion starts once it is up. */
    if (port_net_start() == ESP_OK) port_report_memory("wifi");
#if CONFIG_ESP200_BLE_KEYBOARD
    err = port_ble_keyboard_start();
    if (err == ESP_OK)
        port_report_memory("bluetooth");
    else
        ESP_LOGE(TAG, "no Bluetooth keyboard (%s)", esp_err_to_name(err));
#endif
#if CONFIG_ESP200_I2C_KEYBOARD
    err = port_i2c_keyboard_start();
    if (err == ESP_OK)
        port_report_memory("i2c keyboard");
    else
        ESP_LOGE(TAG, "no I2C keyboard (%s)", esp_err_to_name(err));
#endif
#if CONFIG_ESP200_STORAGE_TEST
    port_storage_test();
    port_report_memory("storage test");
#endif

    /* Quitting the editor (F8, Ctrl+Q) starts it again: there is nothing
     * else to go to yet. If it cannot start at all, show the demo. */
    for (;;) {
        /* A card put in after start-up is mounted here. */
        port_storage_sd_mount();
        int status = e200_app_run(NULL);
        if (status != 0) break;
        ESP_LOGI(TAG, "the editor was closed; starting it again");
    }
    ESP_LOGE(TAG, "the editor could not start; showing the demo");
    int status = e200_demo_run();
    ESP_LOGW(TAG, "the demo ended with status %d", status);
}
