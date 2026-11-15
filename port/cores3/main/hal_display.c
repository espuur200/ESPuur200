/* Display: the CoreS3-SE's 320x240 ILI9342C on SPI2 (SCK G36, MOSI G37,
 * CS G3, D/C G35) through esp_lcd's SPI panel IO, at 40 MHz as M5GFX
 * drives it.
 *
 * Only standard MIPI DCS commands are sent. Boards have shipped with an
 * ILI9342C and, later, an ILI9342E, whose vendor power and gamma commands
 * differ; the reset defaults of both show black and white well, which is
 * all a 1-bit framebuffer needs.
 *
 * D/C shares G35 with the SD card's MISO. Until the card is brought up in
 * 13e the bus has no MISO and G35 is a plain output; sharing it needs the
 * pin switched between the two roles around each LCD transfer, as M5GFX
 * does.
 *
 * A flush expands the dirty rectangle to RGB565 a strip of rows at a time,
 * in two DMA-capable buffers taken in turn, so that the next strip is
 * expanded while the previous one is sent. */
#include <string.h>

#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "e200/hal.h"
#include "port.h"

static const char *TAG = "display";

#define LCD_HOST  SPI2_HOST
#define LCD_SCK   36
#define LCD_MOSI  37
#define LCD_CS    3
#define LCD_DC    35
#define LCD_HZ    40000000
#define LCD_W     320
#define LCD_H     240

/* Each strip buffer holds this many full-width rows (12,800 bytes). */
#define STRIP_ROWS  20
#define STRIP_BYTES (LCD_W * STRIP_ROWS * 2)

/* Colours as sent: RGB565, high byte first. Black and white are the same
 * in either byte order and in RGB or BGR. */
#define PAPER 0xFFFFu
#define INK   0x0000u

#define MADCTL_BGR 0x08u

static esp_lcd_panel_io_handle_t io;
static uint16_t *strip[2];
static int next_strip; /* kept across flushes, see flush_rect */

const e200_display_profile *e200_hal_display_profile(void)
{
    return e200_profile_find("320x240");
}

static esp_err_t cmd(int c, const void *param, size_t n)
{
    return esp_lcd_panel_io_tx_param(io, c, param, n);
}

static esp_err_t set_window(int x, int y, int w, int h)
{
    const int x1 = x + w - 1, y1 = y + h - 1;
    const uint8_t cols[4] = {(uint8_t)(x >> 8), (uint8_t)x, (uint8_t)(x1 >> 8), (uint8_t)x1};
    const uint8_t rows[4] = {(uint8_t)(y >> 8), (uint8_t)y, (uint8_t)(y1 >> 8), (uint8_t)y1};
    ESP_RETURN_ON_ERROR(cmd(LCD_CMD_CASET, cols, 4), TAG, "CASET");
    return cmd(LCD_CMD_RASET, rows, 4);
}

esp_err_t port_display_init(void)
{
    const spi_bus_config_t bus = {
        .sclk_io_num = LCD_SCK,
        .mosi_io_num = LCD_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = STRIP_BYTES,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus");

    const esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = LCD_CS,
        .dc_gpio_num = LCD_DC,
        .spi_mode = 0,
        .pclk_hz = LCD_HZ,
        .trans_queue_depth = 2,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io),
                        TAG, "panel IO");

    for (int i = 0; i < 2; i++) {
        strip[i] = heap_caps_malloc(STRIP_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!strip[i]) {
            ESP_LOGE(TAG, "no memory for the strip buffers");
            return ESP_ERR_NO_MEM;
        }
    }

    /* Hardware reset through the expander, then software reset as well,
     * so that the panel starts from its defaults after a warm restart. */
    ESP_RETURN_ON_ERROR(port_lcd_reset(), TAG, "LCD reset");
    ESP_RETURN_ON_ERROR(cmd(LCD_CMD_SWRESET, NULL, 0), TAG, "SWRESET");
    vTaskDelay(pdMS_TO_TICKS(120));
    ESP_RETURN_ON_ERROR(cmd(LCD_CMD_SLPOUT, NULL, 0), TAG, "SLPOUT");
    vTaskDelay(pdMS_TO_TICKS(120));

    const uint8_t colmod = 0x55; /* 16 bits per pixel on the interface */
    const uint8_t madctl = MADCTL_BGR; /* landscape, origin top left */
    ESP_RETURN_ON_ERROR(cmd(LCD_CMD_COLMOD, &colmod, 1), TAG, "COLMOD");
    ESP_RETURN_ON_ERROR(cmd(LCD_CMD_MADCTL, &madctl, 1), TAG, "MADCTL");
    /* The panel shows colours inverted unless this is on. */
    ESP_RETURN_ON_ERROR(cmd(LCD_CMD_INVON, NULL, 0), TAG, "INVON");
    ESP_RETURN_ON_ERROR(cmd(LCD_CMD_IDMOFF, NULL, 0), TAG, "IDMOFF");

    /* Clear to paper before the display and the backlight come on, so the
     * panel's power-on noise is never seen. */
    for (size_t i = 0; i < STRIP_BYTES / 2; i++) strip[0][i] = PAPER;
    for (int y = 0; y < LCD_H; y += STRIP_ROWS) {
        ESP_RETURN_ON_ERROR(set_window(0, y, LCD_W, STRIP_ROWS), TAG, "window");
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_color(io, LCD_CMD_RAMWR, strip[0], STRIP_BYTES),
                            TAG, "clear");
    }
    next_strip = 1;
    ESP_RETURN_ON_ERROR(cmd(LCD_CMD_DISPON, NULL, 0), TAG, "DISPON");
    ESP_RETURN_ON_ERROR(port_backlight(200), TAG, "backlight");
    ESP_LOGI(TAG, "ILI9342C ready, %dx%d", LCD_W, LCD_H);
    return ESP_OK;
}

/* Expand rows y..y+h-1 of columns x..x+w-1 into `out`. */
static void expand(const e200_fb *fb, int x, int y, int w, int h, uint16_t *out)
{
    for (int r = 0; r < h; r++) {
        const uint8_t *row = fb->bits + (size_t)(y + r) * fb->stride;
        int px = x;
        /* Up to the first whole byte, then eight pixels at a time. */
        for (; px < x + w && (px & 7); px++)
            *out++ = (row[px >> 3] >> (7 - (px & 7))) & 1u ? INK : PAPER;
        for (; px + 8 <= x + w; px += 8) {
            uint8_t b = row[px >> 3];
            if (b == 0x00) {
                for (int i = 0; i < 8; i++) *out++ = PAPER;
            } else if (b == 0xFF) {
                for (int i = 0; i < 8; i++) *out++ = INK;
            } else {
                for (int i = 7; i >= 0; i--) *out++ = (b >> i) & 1u ? INK : PAPER;
            }
        }
        for (; px < x + w; px++)
            *out++ = (row[px >> 3] >> (7 - (px & 7))) & 1u ? INK : PAPER;
    }
}

/* esp_lcd sends a command only after every queued colour transfer has
 * finished, so once a strip is queued the other buffer is free: its
 * transfer ended before this one's command went out. The buffers are taken
 * in turn across flushes too, since the last strip of one flush may still
 * be going out when the next flush starts. */
static esp_err_t flush_rect(const e200_fb *fb, e200_rect d)
{
    const int rows_per_strip = (int)(STRIP_BYTES / 2) / d.w;
    for (int y = d.y; y < d.y + d.h; y += rows_per_strip) {
        int h = d.y + d.h - y;
        if (h > rows_per_strip) h = rows_per_strip;
        uint16_t *buf = strip[next_strip];
        next_strip ^= 1;
        expand(fb, d.x, y, d.w, h, buf);
        ESP_RETURN_ON_ERROR(set_window(d.x, y, d.w, h), TAG, "window");
        ESP_RETURN_ON_ERROR(
            esp_lcd_panel_io_tx_color(io, LCD_CMD_RAMWR, buf, (size_t)d.w * (size_t)h * 2), TAG,
            "pixels");
    }
    return ESP_OK;
}

void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty)
{
    static bool first = true;

    /* Clip to the panel; the framebuffer is the panel's size, but a driver
     * should not trust that. */
    int x0 = dirty.x < 0 ? 0 : dirty.x, y0 = dirty.y < 0 ? 0 : dirty.y;
    int x1 = dirty.x + dirty.w, y1 = dirty.y + dirty.h;
    if (x1 > fb->width) x1 = fb->width;
    if (y1 > fb->height) y1 = fb->height;
    if (x1 > LCD_W) x1 = LCD_W;
    if (y1 > LCD_H) y1 = LCD_H;
    if (!io || x1 <= x0 || y1 <= y0) return;
    e200_rect d = {(int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0), (int16_t)(y1 - y0)};

    int64_t t0 = esp_timer_get_time();
    esp_err_t err = flush_rect(fb, d);
    int64_t us = esp_timer_get_time() - t0;
    if (err != ESP_OK)
        ESP_LOGE(TAG, "flush failed: %s", esp_err_to_name(err));
    else
        ESP_LOGD(TAG, "flush %dx%d at %d,%d: %lld us", d.w, d.h, d.x, d.y, (long long)us);

    if (first) {
        /* The last strip may still be going out; this measures the CPU
         * side, which is what the main loop waits for. */
        ESP_LOGI(TAG, "first flush %dx%d: %lld us", d.w, d.h, (long long)us);
        port_report_memory("first flush");
        first = false;
    }
}
