/* Display: the ESP32-S3-Touch-LCD-5's 800x480 RGB panel, through esp_lcd's
 * RGB panel driver, with no frame buffer (design B of
 * docs/dev/hardware/Port-Waveshare5.md).
 *
 * The panel has no controller of its own to keep an image: the LCD
 * peripheral scans it out all the time, at 16 MHz (816 x 496 clocks a
 * frame, about 40 Hz). Timings and pins are Waveshare's demo's
 * (waveshare_rgb_lcd_port.c): 16 data lines, B3-B7 G2-G7 R3-R7 in that
 * order, data clocked out on PCLK's falling edge. The reset and the
 * backlight are on the CH422G (board.c).
 *
 * The driver's usual way (design A) keeps a 768,000 B RGB565 frame in
 * PSRAM and copies it into bounce buffers in an interrupt. Tried first in
 * W2: the picture shimmered all the time while flash was written (the cache
 * is off then, so the copy stalls) and while PSRAM was busy. Here instead
 * the interrupt expands rows of `image`, the 1-bit picture (48,000 B in
 * internal RAM), straight into the bounce buffers, a byte to eight pixels
 * through a table. The interrupt, the table and the image are all in
 * internal RAM, so the scan runs on while the cache is off
 * (CONFIG_LCD_RGB_ISR_IRAM_SAFE) and PSRAM plays no part in it.
 *
 * The interrupt costs about 5,200 cycles a refill, 4,700 refills a
 * second: about 10 % of one core. The CPU stays at 240 MHz while the panel
 * is lit (cpu_lock below).
 *
 * A flush copies the rows that differ from `image` into it; the next frame
 * shows them. A frame scanned during the copy may show half of the change
 * for 25 ms, which is not visible in practice.
 *
 * The same image serves the screen dump (port_display_dump), in the
 * CoreS3-SE's format.
 *
 * Not done here: stopping the scan in short idle. ESP-IDF 6.1's RGB driver
 * has no call for that short of deleting the panel, and it holds a
 * no-light-sleep lock for the panel's life; that belongs to W7. */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_cpu.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"

#include "e200/hal.h"
#include "board.h"
#include "port.h"

static const char *TAG = "display";

#define LCD_W        800
#define LCD_H        480
#define LCD_STRIDE   (LCD_W / 8)
#define LCD_PCLK_HZ  16000000
/* Rows per bounce buffer: two of 6,400 B in internal RAM. Each is refilled
 * 120 times a frame; a refill has 204 us before the scan needs it. */
#define BOUNCE_ROWS  4

/* RGB565. Black and white are the same in either byte order. */
#define PAPER 0xFFFFu
#define INK   0x0000u

static esp_lcd_panel_handle_t panel;

/* The CPU at full speed while the panel is lit. Measured in W2: each
 * change between 80 and 240 MHz (power.c's frequency scaling, between
 * keys) held the refill interrupt off for up to about 0.5 ms, and some 3
 * refills a second came after the scan had used up the other buffer, which
 * showed as flicker. At 240 MHz throughout the longest gap between refills
 * was 280 us, none late. Buffers big enough to ride it out would cost some
 * 50 KB of internal RAM. */
static esp_pm_lock_handle_t cpu_lock;
static bool asleep;

/* What the panel shows, one bit per pixel like the framebuffer, a set bit
 * ink: zero (all paper) at start. In .bss, so in internal RAM and in one
 * piece. */
static uint8_t image[LCD_H][LCD_STRIDE];
static bool shown_any; /* a flush has drawn into it */

/* Eight RGB565 pixels for each byte of the image, the leftmost pixel in
 * the top bit, as four words: 4 KB in internal RAM. */
static union {
    uint16_t px[256][8];
    uint32_t w[256][4];
} expand8;

/* The interrupt's cost, for the log. */
static volatile uint32_t fill_count, fill_cycles;

static IRAM_ATTR bool fill(esp_lcd_panel_handle_t p, void *bounce, int pos_px, int len_bytes,
                           void *ctx)
{
    (void)p;
    (void)ctx;
    uint32_t c0 = esp_cpu_get_cycle_count();
    const uint8_t *src = &image[0][0] + pos_px / 8;
    uint32_t *out = bounce;
    for (int n = len_bytes / 16; n > 0; n--, out += 4) {
        const uint32_t *e = expand8.w[*src++];
        out[0] = e[0];
        out[1] = e[1];
        out[2] = e[2];
        out[3] = e[3];
    }
    fill_cycles += esp_cpu_get_cycle_count() - c0;
    fill_count++;
    return false;
}

const e200_display_profile *e200_hal_display_profile(void)
{
    return e200_profile_find("800x480");
}

esp_err_t port_display_init(void)
{
    for (int b = 0; b < 256; b++)
        for (int i = 0; i < 8; i++) expand8.px[b][i] = (b >> (7 - i)) & 1 ? INK : PAPER;

    ESP_RETURN_ON_ERROR(port_lcd_reset(), TAG, "LCD reset");

    const esp_lcd_rgb_panel_config_t cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings =
            {
                .pclk_hz = LCD_PCLK_HZ,
                .h_res = LCD_W,
                .v_res = LCD_H,
                .hsync_pulse_width = 4,
                .hsync_back_porch = 8,
                .hsync_front_porch = 8,
                .vsync_pulse_width = 4,
                .vsync_back_porch = 8,
                .vsync_front_porch = 8,
                .flags.pclk_active_neg = 1,
            },
        .data_width = 16,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .out_color_format = LCD_COLOR_FMT_RGB565,
        .bounce_buffer_size_px = LCD_W * BOUNCE_ROWS,
        .dma_burst_size = 64,
        .hsync_gpio_num = 46,
        .vsync_gpio_num = 3,
        .de_gpio_num = 5,
        .pclk_gpio_num = 7,
        .disp_gpio_num = -1,
        .data_gpio_nums = {14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40},
        .flags.no_fb = 1,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_rgb_panel(&cfg, &panel), TAG, "RGB panel");
    const esp_lcd_rgb_panel_event_callbacks_t cbs = {.on_bounce_empty = fill};
    ESP_RETURN_ON_ERROR(esp_lcd_rgb_panel_register_event_callbacks(panel, &cbs, NULL), TAG,
                        "callbacks");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "panel init");
    /* The image is all paper, so the backlight shows no power-on noise. */
    ESP_RETURN_ON_ERROR(port_backlight_on(true), TAG, "backlight");
    ESP_RETURN_ON_ERROR(esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "display", &cpu_lock), TAG,
                        "PM lock");
    esp_pm_lock_acquire(cpu_lock);
    ESP_LOGI(TAG, "RGB panel ready, %dx%d at %d MHz, no frame buffer, bounce buffers %d rows",
             LCD_W, LCD_H, LCD_PCLK_HZ / 1000000, BOUNCE_ROWS);
    return ESP_OK;
}

/* Short idle (power.c): the backlight off. The scan goes on (see above),
 * but unseen, so the CPU may slow down meanwhile. */
esp_err_t port_display_sleep(bool sleep)
{
    if (!panel || sleep == asleep) return ESP_OK;
    if (sleep) {
        ESP_RETURN_ON_ERROR(port_backlight_on(false), TAG, "backlight off");
        esp_pm_lock_release(cpu_lock);
    } else {
        esp_pm_lock_acquire(cpu_lock);
        ESP_RETURN_ON_ERROR(port_backlight_on(true), TAG, "backlight on");
    }
    asleep = sleep;
    return ESP_OK;
}

/* The backlight is on or off; there are no levels to step through. */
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

/* Not developed further (CLAUDE.md): the picture is not turned, and Setup
 * does not offer it. */
int e200_hal_display_rotation(int degrees)
{
    (void)degrees;
    return -1;
}

int e200_hal_brightness(int delta)
{
    (void)delta;
    return -1;
}

/* For the latency trace: the key waiting for its screen update. When
 * several keys share a flush, the first one is timed. */
static const char *trace_name;
static int64_t trace_arrived;
static int64_t last_flush_us;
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

    /* The framebuffer marks everything it draws, so nothing outside the
     * dirty rows can differ, and comparing whole rows is as cheap as part
     * of them. */
    int y0 = dirty.y < 0 ? 0 : dirty.y;
    int y1 = dirty.y + dirty.h;
    int width = fb->width < LCD_W ? fb->width : LCD_W;
    int height = fb->height < LCD_H ? fb->height : LCD_H;
    if (y1 > height) y1 = height;
    if (!panel || dirty.w <= 0 || y1 <= y0) return;

    const size_t nbytes = (size_t)(width + 7) / 8;
    int64_t t0 = esp_timer_get_time();
    int rows = 0;
    for (int y = y0; y < y1; y++) {
        /* The shades in black and white: the panel shows only those. */
        uint8_t now[E200_FB_MAX_DIM / 8];
        e200_fb_mono_row(fb, y, now);
        if (memcmp(now, image[y], nbytes) == 0) continue;
        memcpy(image[y], now, nbytes);
        rows++;
    }
    shown_any = true;
    int64_t us = esp_timer_get_time() - t0;
    last_flush_us = us;
    last_flush_rows = rows;
    ESP_LOGD(TAG, "flush rows %d-%d: %d changed, %lld us", y0, y1 - 1, rows, (long long)us);

    if (first) {
        uint32_t n = fill_count, c = fill_cycles;
        ESP_LOGI(TAG, "first flush %dx%d: %d rows, %lld us; scan refills so far %lu, %lu cycles each",
                 width, y1 - y0, rows, (long long)us, (unsigned long)n,
                 (unsigned long)(n ? c / n : 0));
        port_report_memory("first flush");
        first = false;
    }
}

/* The screen dump, in the CoreS3-SE's format (port/cores3/main/hal_display.c),
 * which tools/device_screenshot.py reads. */
void port_display_dump(void)
{
    if (!shown_any) {
        printf("\n[e200-screen none: nothing shown yet]\n");
        fflush(stdout);
        return;
    }
    static const char hex[] = "0123456789abcdef";
    char line[2 * LCD_STRIDE + 2];
    uint32_t sum = 2166136261u;
    printf("\n[e200-screen %d %d]\n", LCD_W, LCD_H);
    for (int y = 0; y < LCD_H; y++) {
        for (size_t i = 0; i < LCD_STRIDE; i++) {
            uint8_t b = image[y][i];
            line[2 * i] = hex[b >> 4];
            line[2 * i + 1] = hex[b & 15u];
            sum = (sum ^ b) * 16777619u;
        }
        line[2 * LCD_STRIDE] = '\n';
        fwrite(line, 1, 2 * LCD_STRIDE + 1, stdout);
    }
    printf("[e200-screen end fnv1a=%08lx]\n", (unsigned long)sum);
    fflush(stdout);
}
