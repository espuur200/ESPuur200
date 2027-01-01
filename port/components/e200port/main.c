/* ESPuur200 on an ESP32-S3 board: the start-up every board shares.
 *
 * The editor runs on the board's panel, typed from the serial console
 * (13d) and a keyboard (13h), with the notes on the SD card and the
 * settings in flash (13e), and completion over Wi-Fi (13f). The board's own
 * parts are behind port.h. */
#include <stdio.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "e200/app.h"
#include "e200/chat.h"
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

/* The end of each [e200-chat] line: the conversation worker's stack
 * margin and the internal heap, measured on that worker. */
static void chat_trace_extra(char *out, size_t cap)
{
    snprintf(out, cap, "internal free %u min %u; worker stack margin %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

/* Why the chip started: after a crash the log before it is often lost
 * with the USB connection, and this is all there is. */
static const char *reset_reason(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart";
    case ESP_RST_PANIC: return "CRASH";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "WATCHDOG";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_USB: return "USB";
    default: return "other";
    }
}

void app_main(void)
{
    e200_chat_trace_extra = chat_trace_extra;
    /* Keys first: it moves the console's output onto the driver, and the
     * rest of start-up logs through it. */
    esp_err_t err = port_keys_init();
    if (err != ESP_OK) ESP_LOGE(TAG, "no keys (%s)", esp_err_to_name(err));
    ESP_LOGI(TAG, "started by: %s (%d)", reset_reason(), (int)esp_reset_reason());
    port_report_memory("start");
    err = port_board_init();
    if (err == ESP_OK) err = port_display_init();
    if (err != ESP_OK)
        ESP_LOGE(TAG, "display start-up failed (%s); running without it", esp_err_to_name(err));
    /* The time from the RTC, so that what is captured before the network
     * is up has a date. */
    port_clock_start();
    /* Frequency scaling, light sleep and the idle states (power.c). */
    port_power_init();
    port_storage_flash_mount();
    port_storage_sd_mount();
    port_fonts_start();
    port_report_memory("storage");
    /* A dictionary from the console, before the radios need the memory. */
    port_keys_take_dict();
    /* Wi-Fi joins in the background; completion starts once it is up. */
    if (port_net_start() == ESP_OK) {
        port_report_memory("wifi");
#if CONFIG_ESP200_TAILNET
        if (port_tailnet_start() == ESP_OK) port_report_memory("tailnet");
#endif
    }
    /* The one keyboard the settings choose (keyboard.c). */
    port_keyboard_start();
#if CONFIG_ESP200_STORAGE_TEST
    port_storage_test();
    port_report_memory("storage test");
#endif
#if CONFIG_ESP200_CALC_BENCH
    port_calc_bench();
#endif
#if CONFIG_ESP200_OPUS_BENCH
    port_opus_bench();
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
