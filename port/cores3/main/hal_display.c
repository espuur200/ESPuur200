/* Display: the CoreS3-SE's 320x240 ILI9342C on SPI2 (SCK G36, MOSI G37,
 * CS G3, D/C G35) through esp_lcd's SPI panel IO, at 40 MHz as M5GFX
 * drives it.
 *
 * Only standard MIPI DCS commands are sent. Boards have shipped with an
 * ILI9342C and, later, an ILI9342E, whose vendor power and gamma commands
 * differ; the reset defaults of both show black and white well. The greys
 * (ADR-0006) and colours on those defaults are still to be judged by eye
 * on both kinds of unit.
 *
 * The framebuffer is 2 bits a pixel, its four shades sent as the LCD
 * greys, or RGB565 when the build chooses full colour
 * (CONFIG_ESP200_FB_RGB565).
 *
 * D/C shares G35 with the SD card's MISO. The bus is set up in storage.c
 * with G35 as MISO; esp_lcd drives the pin as D/C only during its own
 * transactions (see storage.c).
 *
 * A flush sends only the rows that differ from what the panel shows (a
 * copy of it is kept), narrowed to the columns that differ. It expands or
 * copies them to RGB565 a strip of rows at a time, in two DMA-capable buffers taken in
 * turn, so that the next strip is expanded while the previous one is
 * sent.
 *
 * The same copy serves the screen dump (port_display_dump), a debugging
 * aid: it is what the panel shows, and unlike the app's framebuffer it
 * lives as long as the program. */
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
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
#include "nvs.h"
#include "nvs_flash.h"

#include "e200/hal.h"
#include "board.h"
#include "port.h"

static const char *TAG = "display";

#define LCD_HOST  SPI2_HOST
#define LCD_CS    3
#define LCD_DC    35
#define LCD_HZ    40000000
#define LCD_W     320
#define LCD_H     240

/* Each strip buffer holds this many full-width rows (12,800 bytes). */
#define STRIP_ROWS  20
#define STRIP_BYTES (LCD_W * STRIP_ROWS * 2)

/* White as sent: the same in either byte order and in RGB or BGR. */
#define PAPER 0xFFFFu

#define MADCTL_BGR 0x08u
/* Row and column address order reversed: the picture turned 180 degrees,
 * with windows still given in the framebuffer's coordinates. */
#define MADCTL_MY  0x80u
#define MADCTL_MX  0x40u

static int rotation; /* 0 or 180 (e200_hal_display_rotation) */

static uint8_t madctl_value(void)
{
    return (uint8_t)(MADCTL_BGR | (rotation == 180 ? MADCTL_MY | MADCTL_MX : 0u));
}

/* Brightness levels 1..BRIGHT_MAX, one per step of the AXP2101's DLDO1
 * that port_backlight uses (about 2.5 V to 3.3 V). Level 7 is what the
 * backlight was before it could be changed. The level is kept in NVS. */
#define BRIGHT_MAX     9
#define BRIGHT_DEFAULT 7
#define NVS_SPACE      "e200"
#define NVS_BRIGHT     "bright"

static int bright = BRIGHT_DEFAULT;

/* A colour as the panel takes it: RGB565, high byte first. */
static uint16_t panel565(uint16_t c)
{
    return (uint16_t)((c << 8) | (c >> 8));
}

static uint16_t to565(e200_color c)
{
    return (uint16_t)(((c >> 8) & 0xF800u) | ((c >> 5) & 0x07E0u) | ((c >> 3) & 0x001Fu));
}

/* The four shades as sent, white first: the LCD greys of ADR-0006. */
static uint16_t shade_px[4];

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

/* port_backlight's scale (1..255) for a level: the lowest value that
 * gives the level's step. */
static uint8_t backlight_value(int level)
{
    int v = (level + 19) * 32 - 641;
    return (uint8_t)(v < 1 ? 1 : v > 255 ? 255 : v);
}

static void bright_load(void)
{
    /* NVS is set up here, before hal_net.c and ble_keyboard.c call the
     * same again. A partition that needs erasing leaves the default: those
     * erase it later. */
    if (nvs_flash_init() != ESP_OK) return;
    nvs_handle_t h;
    if (nvs_open(NVS_SPACE, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t v;
    if (nvs_get_u8(h, NVS_BRIGHT, &v) == ESP_OK && v >= 1 && v <= BRIGHT_MAX) bright = v;
    nvs_close(h);
}

static void bright_save(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_SPACE, NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_u8(h, NVS_BRIGHT, (uint8_t)bright) != ESP_OK || nvs_commit(h) != ESP_OK)
        ESP_LOGW(TAG, "brightness not kept");
    nvs_close(h);
}

esp_err_t port_display_init(void)
{
    bright_load();

    ESP_RETURN_ON_ERROR(port_spi_init(STRIP_BYTES), TAG, "SPI bus");
    for (int i = 0; i < 4; i++) shade_px[i] = panel565(to565(e200_shade_color(i)));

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
    /* CS held high through light sleep (power.c), so that the panel never
     * clocks in noise from a floating bus. */
    gpio_sleep_sel_dis(LCD_CS);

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
    const uint8_t madctl = madctl_value(); /* landscape, origin top left (or turned) */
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
    ESP_RETURN_ON_ERROR(port_backlight(backlight_value(bright)), TAG, "backlight");
    ESP_LOGI(TAG, "ILI9342C ready, %dx%d, brightness %d/%d", LCD_W, LCD_H, bright, BRIGHT_MAX);
    return ESP_OK;
}

/* Short idle (power.c). In sleep the panel keeps its memory, and its
 * interface still takes writes, so flushes go on as usual. The ILI9342C
 * wants 5 ms after sleep out before the next command, and 120 ms between
 * sleep in and sleep out. */
static bool asleep;
static int64_t slept_at_us;

esp_err_t port_display_sleep(bool sleep)
{
    if (!io || sleep == asleep) return ESP_OK;
    if (sleep) {
        ESP_RETURN_ON_ERROR(port_backlight(0), TAG, "backlight off");
        ESP_RETURN_ON_ERROR(cmd(LCD_CMD_DISPOFF, NULL, 0), TAG, "DISPOFF");
        ESP_RETURN_ON_ERROR(cmd(LCD_CMD_SLPIN, NULL, 0), TAG, "SLPIN");
        slept_at_us = esp_timer_get_time();
    } else {
        int64_t since_us = esp_timer_get_time() - slept_at_us;
        if (since_us < 120000) vTaskDelay(pdMS_TO_TICKS((120000 - since_us) / 1000 + 1));
        ESP_RETURN_ON_ERROR(cmd(LCD_CMD_SLPOUT, NULL, 0), TAG, "SLPOUT");
        vTaskDelay(pdMS_TO_TICKS(5));
        ESP_RETURN_ON_ERROR(cmd(LCD_CMD_DISPON, NULL, 0), TAG, "DISPON");
        ESP_RETURN_ON_ERROR(port_backlight(backlight_value(bright)), TAG, "backlight on");
    }
    asleep = sleep;
    return ESP_OK;
}

/* An LCD shows each flush as it is: nothing to clear. */
void e200_hal_display_new_screen(void)
{
}

void e200_hal_display_refresh(void)
{
}

/* An LCD: no e-paper style to choose. */
int e200_hal_ink_style(int style)
{
    (void)style;
    return -1;
}

int e200_hal_brightness(int delta)
{
    if (!io) return -1;
    int level = bright + delta;
    if (level < 1) level = 1;
    if (level > BRIGHT_MAX) level = BRIGHT_MAX;
    if (level != bright) {
        bright = level;
        /* While asleep the backlight stays off; waking puts on the new level. */
        if (!asleep && port_backlight(backlight_value(bright)) != ESP_OK)
            ESP_LOGW(TAG, "backlight not set");
        bright_save();
        ESP_LOGI(TAG, "brightness %d/%d", bright, BRIGHT_MAX);
    }
    return bright;
}

/* Expand rows y..y+h-1 of columns x..x+w-1 into `out`. */
static void expand(const e200_fb *fb, int x, int y, int w, int h, uint16_t *out)
{
    for (int r = 0; r < h; r++) {
        if (fb->format == E200_FB_FORMAT_RGB565) {
            const uint16_t *row = fb->rgb + (size_t)(y + r) * fb->width;
            for (int px = x; px < x + w; px++) *out++ = panel565(row[px]);
            continue;
        }
        const uint8_t *hi = fb->hi + (size_t)(y + r) * fb->stride;
        const uint8_t *lo = fb->lo + (size_t)(y + r) * fb->stride;
        int px = x;
        /* Up to the first whole byte, then eight pixels at a time. */
        for (; px < x + w && (px & 7); px++) {
            unsigned sh = 7u - (unsigned)(px & 7);
            *out++ = shade_px[((hi[px >> 3] >> sh) & 1u) << 1 | ((lo[px >> 3] >> sh) & 1u)];
        }
        for (; px + 8 <= x + w; px += 8) {
            uint8_t bh = hi[px >> 3], bl = lo[px >> 3];
            if ((bh | bl) == 0x00) {
                for (int i = 0; i < 8; i++) *out++ = shade_px[E200_SHADE_W];
            } else if ((bh & bl) == 0xFF) {
                for (int i = 0; i < 8; i++) *out++ = shade_px[E200_SHADE_K];
            } else {
                for (int i = 7; i >= 0; i--)
                    *out++ = shade_px[((bh >> i) & 1u) << 1 | ((bl >> i) & 1u)];
            }
        }
        for (; px < x + w; px++) {
            unsigned sh = 7u - (unsigned)(px & 7);
            *out++ = shade_px[((hi[px >> 3] >> sh) & 1u) << 1 | ((lo[px >> 3] >> sh) & 1u)];
        }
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

/* What the panel shows, in the framebuffer's own format (a row of the two
 * planes one after the other, or of RGB565 pixels), so that a flush sends
 * only what differs. The editor draws the whole screen afresh for each
 * key, so its dirty rectangle is nearly always the whole panel, while a
 * key changes a line or two. Taken at the first flush: 19,200 bytes of
 * internal RAM for 2 bits a pixel, 153,600 of PSRAM in colour; all
 * white, as port_display_init left the panel. */
static uint8_t *shown;
static size_t shown_row; /* bytes a row */
static int shown_w, shown_h, shown_format;
static bool shown_unknown; /* a flush failed part way: compare every row */

/* Changed rows closer together than this go out as one band: a band costs
 * a few commands, a row of 320 pixels 128 us on the wire. */
#define BAND_GAP 4

/* Copy row y of the framebuffer into `shown`, or compare it with it. */
static void row_take(const e200_fb *fb, int y, uint8_t *dst)
{
    if (fb->format == E200_FB_FORMAT_RGB565) {
        memcpy(dst, fb->rgb + (size_t)y * fb->width, shown_row);
    } else {
        memcpy(dst, fb->hi + (size_t)y * fb->stride, fb->stride);
        memcpy(dst + fb->stride, fb->lo + (size_t)y * fb->stride, fb->stride);
    }
}

/* The columns [*x0, *x1) of row y that differ from what is shown; false
 * when none do. */
static bool row_differs(const e200_fb *fb, int y, int width, int *x0, int *x1)
{
    const uint8_t *was = shown + (size_t)y * shown_row;
    if (fb->format == E200_FB_FORMAT_RGB565) {
        const uint16_t *now = fb->rgb + (size_t)y * fb->width;
        const uint16_t *w16 = (const uint16_t *)(const void *)was;
        if (memcmp(now, w16, (size_t)width * 2) == 0) return false;
        int a = 0, b = width - 1;
        while (now[a] == w16[a]) a++;
        while (now[b] == w16[b]) b--;
        *x0 = a;
        *x1 = b + 1;
        return true;
    }
    const int n = (width + 7) / 8;
    const uint8_t *hi = fb->hi + (size_t)y * fb->stride, *lo = fb->lo + (size_t)y * fb->stride;
    const uint8_t *whi = was, *wlo = was + fb->stride;
    if (memcmp(hi, whi, (size_t)n) == 0 && memcmp(lo, wlo, (size_t)n) == 0) return false;
    int a = 0, b = n - 1;
    while (hi[a] == whi[a] && lo[a] == wlo[a]) a++;
    while (hi[b] == whi[b] && lo[b] == wlo[b]) b--;
    *x0 = a * 8;
    *x1 = (b + 1) * 8 > width ? width : (b + 1) * 8;
    return true;
}

/* Send rows y0..y1-1, columns x0..x1-1 of each, and record them as shown. */
static esp_err_t send_band(const e200_fb *fb, int y0, int y1, int x0, int x1)
{
    e200_rect r = {(int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0), (int16_t)(y1 - y0)};
    ESP_RETURN_ON_ERROR(flush_rect(fb, r), TAG, "band");
    for (int y = y0; y < y1; y++) row_take(fb, y, shown + (size_t)y * shown_row);
    return ESP_OK;
}

/* Send what differs from `shown` in rows y0..y1-1, whole rows wide: the
 * framebuffer marks everything it draws, so nothing outside the dirty
 * rows can differ, and comparing whole rows is as cheap as part of them. */
static esp_err_t flush_changes(const e200_fb *fb, int y0, int y1, int width, int *rows_sent)
{
    int band_y0 = -1, band_last = -1, bx0 = 0, bx1 = 0;
    *rows_sent = 0;
    for (int y = y0; y < y1; y++) {
        int x0, x1;
        if (!row_differs(fb, y, width, &x0, &x1)) {
            if (band_y0 >= 0 && y - band_last > BAND_GAP) {
                ESP_RETURN_ON_ERROR(send_band(fb, band_y0, band_last + 1, bx0, bx1), TAG,
                                    "band");
                *rows_sent += band_last + 1 - band_y0;
                band_y0 = -1;
            }
            continue;
        }
        if (band_y0 < 0) {
            band_y0 = y;
            bx0 = x0;
            bx1 = x1;
        } else {
            if (x0 < bx0) bx0 = x0;
            if (x1 > bx1) bx1 = x1;
        }
        band_last = y;
    }
    if (band_y0 >= 0) {
        ESP_RETURN_ON_ERROR(send_band(fb, band_y0, band_last + 1, bx0, bx1), TAG, "band");
        *rows_sent += band_last + 1 - band_y0;
    }
    return ESP_OK;
}

/* For the latency trace: the key waiting for its screen update. When
 * several keys share a flush, the first one is timed. */
static const char *trace_name;
static int64_t trace_arrived;
static int64_t last_flush_us; /* of the last flush, 0 when nothing was sent */
static int last_flush_rows;

void port_trace_key(const char *name, int64_t arrived_us)
{
    if (trace_name) return;
    trace_name = name;
    trace_arrived = arrived_us;
}

static void flush(const e200_fb *fb, e200_rect dirty);

void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty)
{
    last_flush_us = 0;
    last_flush_rows = 0;
    flush(fb, dirty);
    if (trace_name) {
        /* Straight to the console, like the screen dump, for
         * tools/ime_bench.py. */
        printf("[e200-lat] %s: %lld us to the end of the flush; flush %lld us, %d rows\n",
               trace_name, (long long)(esp_timer_get_time() - trace_arrived),
               (long long)last_flush_us, last_flush_rows);
        trace_name = NULL;
    }
}

static void flush(const e200_fb *fb, e200_rect dirty)
{
    static bool first = true;

    /* Clip to the panel; the framebuffer is the panel's size, but a driver
     * should not trust that. */
    int x0 = dirty.x < 0 ? 0 : dirty.x, y0 = dirty.y < 0 ? 0 : dirty.y;
    int x1 = dirty.x + dirty.w, y1 = dirty.y + dirty.h;
    int width = fb->width < LCD_W ? fb->width : LCD_W;
    int height = fb->height < LCD_H ? fb->height : LCD_H;
    if (x1 > width) x1 = width;
    if (y1 > height) y1 = height;
    if (!io || x1 <= x0 || y1 <= y0) return;
    e200_rect d = {(int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0), (int16_t)(y1 - y0)};

    if (!shown && first) {
        shown_format = fb->format;
        shown_row = fb->format == E200_FB_FORMAT_RGB565 ? (size_t)fb->width * 2
                                                        : 2 * (size_t)fb->stride;
        shown = fb->format == E200_FB_FORMAT_RGB565
                    ? heap_caps_malloc((size_t)height * shown_row, MALLOC_CAP_SPIRAM)
                    : heap_caps_malloc((size_t)height * shown_row, MALLOC_CAP_INTERNAL);
        shown_w = width;
        shown_h = height;
        if (shown) {
            /* All white, as the panel was cleared. */
            if (fb->format == E200_FB_FORMAT_RGB565)
                memset(shown, 0xFF, (size_t)height * shown_row);
            else
                memset(shown, 0, (size_t)height * shown_row);
        } else {
            ESP_LOGW(TAG, "no memory for the shown copy; flushing whole rectangles");
        }
    }

    if (shown && shown_unknown) {
        y0 = 0;
        y1 = height;
    }

    int64_t t0 = esp_timer_get_time();
    int rows = d.h;
    esp_err_t err = shown && fb->format == shown_format
                        ? flush_changes(fb, y0, y1, width, &rows)
                        : flush_rect(fb, d);
    int64_t us = esp_timer_get_time() - t0;
    last_flush_us = us;
    last_flush_rows = rows;
    if (err != ESP_OK) {
        /* What the panel shows is not known now; send everything next time. */
        if (shown) {
            memset(shown, 0xA5, (size_t)height * shown_row);
            shown_unknown = true;
        }
        ESP_LOGE(TAG, "flush failed: %s", esp_err_to_name(err));
    } else {
        shown_unknown = false;
        ESP_LOGD(TAG, "flush %dx%d at %d,%d: %d rows changed, %lld us", d.w, d.h, d.x, d.y, rows,
                 (long long)us);
    }

    if (first) {
        /* The last strip may still be going out; this measures the CPU
         * side, which is what the main loop waits for. */
        ESP_LOGI(TAG, "first flush %dx%d: %lld us", d.w, d.h, (long long)us);
        port_report_memory("first flush");
        first = false;
    }
}

/* MADCTL turns the panel's addressing, not what it holds: the shown copy no
 * longer matches the glass, so every row goes again at the next flush. */
int e200_hal_display_rotation(int degrees)
{
    if ((degrees == 0 || degrees == 180) && degrees != rotation) {
        rotation = degrees;
        if (io) {
            const uint8_t madctl = madctl_value();
            if (cmd(LCD_CMD_MADCTL, &madctl, 1) != ESP_OK) ESP_LOGW(TAG, "MADCTL not sent");
            if (shown) {
                memset(shown, 0xA5, (size_t)shown_h * shown_row);
                shown_unknown = true;
            }
        }
        ESP_LOGI(TAG, "rotation %d", rotation);
    }
    return rotation;
}

/* The screen dump, in a form tools/device_screenshot.py reads:
 *
 *   [e200-screen W H BITS]
 *   one line per row in hex: for BITS 2, (W + 3) / 4 bytes, four pixels a
 *   byte, the leftmost in the top two bits, each a shade (0 white, 1 light
 *   grey, 2 dark grey, 3 black); for BITS 16, W RGB565 pixels, high byte
 *   first
 *   [e200-screen end fnv1a=XXXXXXXX]
 *
 * (A board with a 1-bit image leaves BITS out: (W + 7) / 8 bytes, a set
 * bit black.) The checksum (32-bit FNV-1a of the row bytes) lets the tool
 * notice a log line from another task landing in the middle, or bytes the
 * console dropped. When there is nothing to send, one line says why:
 *   [e200-screen none: REASON] */
void port_display_dump(void)
{
    if (!shown || shown_unknown) {
        printf("\n[e200-screen none: %s]\n",
               !shown ? "nothing shown yet" : "a flush failed; the panel is not known");
        fflush(stdout);
        return;
    }
    const bool colour = shown_format == E200_FB_FORMAT_RGB565;
    const size_t nbytes = colour ? (size_t)shown_w * 2 : ((size_t)shown_w + 3) / 4;
    static char line[2 * LCD_W * 2 + 2];
    static uint8_t row[LCD_W * 2];
    static const char hex[] = "0123456789abcdef";
    uint32_t sum = 2166136261u;
    const size_t stride = shown_row / 2; /* of one plane, for 2 bits */
    printf("\n[e200-screen %d %d %d]\n", shown_w, shown_h, colour ? 16 : 2);
    for (int y = 0; y < shown_h; y++) {
        const uint8_t *was = shown + (size_t)y * shown_row;
        if (colour) {
            const uint16_t *px = (const uint16_t *)(const void *)was;
            for (int x = 0; x < shown_w; x++) {
                row[2 * x] = (uint8_t)(px[x] >> 8);
                row[2 * x + 1] = (uint8_t)px[x];
            }
        } else {
            memset(row, 0, nbytes);
            for (int x = 0; x < shown_w; x++) {
                unsigned sh = 7u - (unsigned)(x & 7);
                unsigned s = ((was[x >> 3] >> sh) & 1u) << 1 | ((was[stride + (x >> 3)] >> sh) & 1u);
                row[x >> 2] |= (uint8_t)(s << (6 - 2 * (x & 3)));
            }
        }
        for (size_t i = 0; i < nbytes; i++) {
            line[2 * i] = hex[row[i] >> 4];
            line[2 * i + 1] = hex[row[i] & 15u];
            sum = (sum ^ row[i]) * 16777619u;
        }
        line[2 * nbytes] = '\n';
        fwrite(line, 1, 2 * nbytes + 1, stdout);
    }
    printf("[e200-screen end fnv1a=%08lx]\n", (unsigned long)sum);
    fflush(stdout);
}
