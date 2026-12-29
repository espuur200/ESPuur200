/* The Tab5's touch panel (the ST7123 and ST7121 variants have it in the
 * display chip, at 0x55 on the main I2C bus), turned into keys. The editor has
 * no pointer, so a touch does what a key does:
 *   a tap on the function-key row at the bottom is that F key,
 *   a tap on the title row at the top is Menu,
 *   a swipe up or down is Page Down or Page Up, left or right is Right or Left
 *     (Home and End when long).
 * Positions are mapped from the portrait panel to the 640x360 editor screen
 * the way hal_display.c draws it (logical x = (1278 - native row) / 2, y =
 * native column / 2; turned 180 degrees, x and y count from the other
 * ends, so that a tap still lands on what is drawn under it). A tap on
 * text does not place the cursor yet: that needs a pointer event in the
 * core.
 * While the screen is off touches are ignored: the panel is most of what
 * there is to hold the device by, so a touch must not wake it, and a finger
 * already there when the screen comes back counts only once it is lifted. */
#include <stdio.h>
#include <stdlib.h>

#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_st7123.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "port.h"

static const char *TAG = "touch";

#define PANEL_W 720
#define PANEL_H 1280
#define LOGICAL_W 640
#define LOGICAL_H 360
#define POLL_MS 20
#define IDLE_POLL_MS 150
#define TAP_MAX_MOVE 12      /* logical pixels */
#define TAP_MAX_MS 600
#define SWIPE_MIN 60         /* logical pixels */
#define SWIPE_SIDE 80
#define KEY_ROW_Y (LOGICAL_H - 20)

static esp_lcd_touch_handle_t tp;

static void to_logical(uint16_t nx, uint16_t ny, int *x, int *y)
{
    int lx = (PANEL_H - 2 - (int)ny) / 2, ly = (int)nx / 2;
    if (tab5_display_rotation() == 180) {
        lx = LOGICAL_W - 1 - lx;
        ly = LOGICAL_H - 1 - ly;
    }
    *x = lx < 0 ? 0 : lx >= LOGICAL_W ? LOGICAL_W - 1 : lx;
    *y = ly < 0 ? 0 : ly >= LOGICAL_H ? LOGICAL_H - 1 : ly;
}

static void tap(int x, int y)
{
    static const char *const fkeys[10] = {"\x1bOP", "\x1bOQ", "\x1bOR", "\x1bOS", "\x1b[15~",
                                          "\x1b[17~", "\x1b[18~", "\x1b[19~", "\x1b[20~", "\x1b[21~"};
    if (y >= KEY_ROW_Y) {
        int slot = x * 10 / LOGICAL_W;
        port_keys_post_text(fkeys[slot > 9 ? 9 : slot]);
    } else {
        /* The core takes it: opens the menu bar from the top rows, or chooses in the open one. */
        char seq[32];
        snprintf(seq, sizeof seq, "\x1b[57420;%d;%du", x, y);
        port_keys_post_text(seq);
    }
}

static void swipe(int dx, int dy)
{
    if (abs(dy) >= abs(dx)) {
        if (abs(dy) < SWIPE_MIN) return;
        port_keys_post_text(dy < 0 ? "\x1b[6~" : "\x1b[5~");   /* finger up: Page Down */
    } else {
        if (abs(dx) < SWIPE_SIDE) return;
        port_keys_post_text(dx < 0 ? "\x1b[F" : "\x1b[H");   /* finger left: End, right: Home */
    }
}

static void touch_task(void *arg)
{
    (void)arg;
    bool down = false;
    bool wait_lift = false; /* the screen was off: nothing counts until no finger is seen */
    int x0 = 0, y0 = 0, x = 0, y = 0;
    TickType_t t0 = 0;
    for (;;) {
        /* Slower while the screen is off, so that the chip can sleep between looks, and
         * the controller is not read then. */
        const bool off = port_power_idle();
        vTaskDelay(pdMS_TO_TICKS(off ? IDLE_POLL_MS : POLL_MS));
        if (off || port_power_idle()) {
            down = false;
            wait_lift = true;
            continue;
        }
        if (esp_lcd_touch_read_data(tp) != ESP_OK) continue;
        esp_lcd_touch_point_data_t p[1];
        uint8_t n = 0;
        esp_lcd_touch_get_data(tp, p, &n, 1);
        if (wait_lift) {
            if (n == 0) wait_lift = false;
            continue;
        }
        if (n > 0) {
            to_logical(p[0].x, p[0].y, &x, &y);
            if (!down) {
                down = true;
                x0 = x;
                y0 = y;
                t0 = xTaskGetTickCount();
                ESP_LOGI(TAG, "down at %d,%d (native %u,%u)", x, y, p[0].x, p[0].y);
            }
        } else if (down) {
            down = false;
            const int dx = x - x0, dy = y - y0;
            const int ms = (int)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
            if (abs(dx) <= TAP_MAX_MOVE && abs(dy) <= TAP_MAX_MOVE) {
                if (ms <= TAP_MAX_MS) tap(x0, y0);
            } else {
                swipe(dx, dy);
            }
            ESP_LOGI(TAG, "up at %d,%d after %d ms (moved %d,%d)", x, y, ms, dx, dy);
        }
    }
}

esp_err_t tab5_touch_start(void)
{
    i2c_master_bus_handle_t bus;
    ESP_RETURN_ON_ERROR(tab5_i2c(&bus), TAG, "I2C");
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_i2c_config_t ioc = ESP_LCD_TOUCH_IO_I2C_ST7123_CONFIG();
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(bus, &ioc, &io), TAG, "touch IO");
    const esp_lcd_touch_config_t tc = {
        .x_max = PANEL_W, .y_max = PANEL_H,
        .rst_gpio_num = GPIO_NUM_NC, .int_gpio_num = GPIO_NUM_NC,   /* polled; its supply is on */
        .levels = {.reset = 0, .interrupt = 0},
        .flags = {.swap_xy = 0, .mirror_x = 0, .mirror_y = 0},
    };
    /* The controller does not answer while the panel restarts after the screen was off. */
    esp_log_level_set("ST7123", ESP_LOG_NONE);
    esp_log_level_set("lcd_panel.io.i2c", ESP_LOG_NONE);
    ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_st7123(io, &tc, &tp), TAG, "ST712x touch");
    if (xTaskCreate(touch_task, "touch", 3072, NULL, 3, NULL) != pdPASS) return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "touch panel up");
    return ESP_OK;
}
