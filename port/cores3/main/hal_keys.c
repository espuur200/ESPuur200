/* Keyboard. A stub until step 13d reads keys from the USB Serial/JTAG
 * console: no key ever arrives. */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "e200/hal.h"
#include "port.h"

#define REPORT_EVERY_MS 30000

bool e200_hal_key_wait(e200_key_event *ev, int timeout_ms)
{
    static uint64_t next_report = REPORT_EVERY_MS;
    (void)ev;

    /* Waiting forever would hang the caller for good; wait a second at most. */
    if (timeout_ms < 0 || timeout_ms > 1000) timeout_ms = 1000;
    vTaskDelay(pdMS_TO_TICKS(timeout_ms) > 0 ? pdMS_TO_TICKS(timeout_ms) : 1);

    if (e200_hal_millis() >= next_report) {
        port_report_memory("idle");
        next_report += REPORT_EVERY_MS;
    }
    return false;
}
