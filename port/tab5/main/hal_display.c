/* The Tab5's display: a 720x1280 portrait panel (ST7121, ST7123 or ILI9881C
 * by unit) on MIPI-DSI, shown as 1280x720 landscape. The editor's 640x360
 * framebuffer (four shades, or RGB565 in a colour build) is drawn into a
 * 16-bit frame in PSRAM that the DSI bridge scans out all the time, each
 * pixel as a 2x2 block, turned to landscape on the way. Panel bring-up follows Espressif's m5stack_tab5 board
 * support package (Apache-2.0). */
#include <stdio.h>
#include <string.h>

#include "driver/ledc.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "e200/fb.h"
#include "e200/profile.h"

#include "board.h"
#include "port.h"
#include "st7121_init_data.h"
#include "st7123_init_data.h"

static const char *TAG = "display";

#define PANEL_W 720    /* native, portrait */
#define PANEL_H 1280
#define LOGICAL_W 640
#define LOGICAL_H 360
#define BACKLIGHT_GPIO 22
#define DSI_PHY_LDO_CHAN 3
#define DSI_PHY_LDO_MV 2500
#define DSI_LANE_MBPS 1000   /* what Espressif's BSP passes (its 965 constant is unused) */

#define PAPER 0xFFFFu

/* Brightness levels 1..BRIGHT_MAX of the backlight's PWM duty. */
#define BRIGHT_MAX     9
#define BRIGHT_DEFAULT 7

static uint16_t *frame;
static esp_lcd_panel_handle_t panel;
static const e200_fb *shown_fb; /* the framebuffer the editor draws in, for the dump */
/* The four shades as the panel takes them, white first: the LCD greys of
 * ADR-0006. A build in colour (CONFIG_ESP200_FB_RGB565) writes the
 * framebuffer's own RGB565 pixels instead. */
static uint16_t shade_px[4];
static int rotation; /* 0 or 180 (e200_hal_display_rotation) */

static uint16_t to565(e200_color c)
{
    return (uint16_t)(((c >> 8) & 0xF800u) | ((c >> 5) & 0x07E0u) | ((c >> 3) & 0x001Fu));
}
static bool asleep;
static int bright = BRIGHT_DEFAULT;

/* The level is kept in NVS (the same space and key as the other boards'). */
#define NVS_SPACE  "e200"
#define NVS_BRIGHT "bright"

static void bright_load(void)
{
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

const e200_display_profile *e200_hal_display_profile(void)
{
    return e200_profile_find("640x360");
}

static esp_err_t backlight(int percent)
{
    static bool ready;
    if (!ready) {
        ledc_timer_config_t t = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
                                 .timer_num = LEDC_TIMER_0, .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK};
        ledc_channel_config_t c = {.gpio_num = BACKLIGHT_GPIO, .speed_mode = LEDC_LOW_SPEED_MODE,
                                   .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0, .duty = 0};
        ESP_RETURN_ON_ERROR(ledc_timer_config(&t), TAG, "timer");
        ESP_RETURN_ON_ERROR(ledc_channel_config(&c), TAG, "channel");
        ready = true;
    }
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, (uint32_t)(1023 * percent / 100)), TAG, "duty");
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static int level_percent(int level)
{
    return 12 + level * 88 / BRIGHT_MAX;   /* level 9 is full, level 1 is about 22 % */
}

static void commit_rows(int ny0, int ny1)
{
    esp_err_t e = esp_cache_msync(frame + (size_t)ny0 * PANEL_W, (size_t)(ny1 - ny0) * PANEL_W * 2,
                                  ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    if (e != ESP_OK) ESP_LOGE(TAG, "cache write-back: %s", esp_err_to_name(e));
}

/* The DSI link and the panel. ESP-IDF's DSI driver holds a lock that keeps the chip at full
 * speed and out of light sleep for as long as the panel exists, so the screen's idle state
 * deletes it (stop_panel) and the next wake makes it again (start_panel). The LDO for the
 * PHY stays. */
static esp_lcd_dsi_bus_handle_t dsi;
static esp_lcd_panel_io_handle_t dbi_io;
static esp_ldo_channel_handle_t phy;
static tab5_panel panel_variant;

static esp_err_t start_panel(void)
{
    const tab5_panel variant = panel_variant;
    if (!phy) {
        esp_ldo_channel_config_t ldo = {.chan_id = DSI_PHY_LDO_CHAN, .voltage_mv = DSI_PHY_LDO_MV};
        ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo, &phy), TAG, "DSI PHY supply");
    }
    esp_lcd_dsi_bus_config_t bc = {.bus_id = 0, .num_data_lanes = 2,
                                   .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
                                   .lane_bit_rate_mbps = DSI_LANE_MBPS};
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bc, &dsi), TAG, "DSI bus");

    esp_lcd_dbi_io_config_t dbi = {.virtual_channel = 0, .lcd_cmd_bits = 8, .lcd_param_bits = 8};
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(dsi, &dbi, &dbi_io), TAG, "DBI");
    const bool st7121 = variant == TAB5_PANEL_ST7121;
    const esp_lcd_dpi_panel_config_t dpi = {
        .virtual_channel = 0,
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = 70,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 1,
        .video_timing = {.h_size = PANEL_W, .v_size = PANEL_H,
                         .hsync_back_porch = 40, .hsync_pulse_width = 2, .hsync_front_porch = 40,
                         .vsync_back_porch = st7121 ? 24 : 8, .vsync_pulse_width = st7121 ? 20 : 2,
                         .vsync_front_porch = st7121 ? 200 : 220},
    };
    const st7123_vendor_config_t vendor = {
        .init_cmds = st7121 ? disp_init_data_st7121 : disp_init_data_st7123,
        .init_cmds_size = st7121 ? sizeof disp_init_data_st7121 / sizeof disp_init_data_st7121[0]
                                 : sizeof disp_init_data_st7123 / sizeof disp_init_data_st7123[0],
        .mipi_config = {.dsi_bus = dsi, .dpi_config = &dpi},
    };
    const esp_lcd_panel_dev_config_t pc = {
        .reset_gpio_num = -1,                 /* LCD_EN on the expander is the reset */
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = (void *)&vendor,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7123(dbi_io, &pc, &panel), TAG, "panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "init");
    esp_lcd_panel_invert_color(panel, false);
    esp_lcd_panel_mirror(panel, false, false);
    /* The BSP's header says the caller must switch the display on; without it
     * the glass stayed dark although the panel's status said it was on. */
    esp_lcd_panel_disp_on_off(panel, true);
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(panel, 1, (void **)&frame), TAG, "frame");
    return ESP_OK;
}

static void stop_panel(void)
{
    if (!panel) return;
    esp_lcd_panel_disp_on_off(panel, false);
    esp_lcd_panel_del(panel);
    esp_lcd_panel_io_del(dbi_io);
    esp_lcd_del_dsi_bus(dsi);
    panel = NULL;
    dbi_io = NULL;
    dsi = NULL;
    frame = NULL;
}

esp_err_t port_display_init(void)
{
    panel_variant = tab5_panel_variant();
    ESP_RETURN_ON_FALSE(panel_variant == TAB5_PANEL_ST7121 || panel_variant == TAB5_PANEL_ST7123,
                        ESP_ERR_NOT_SUPPORTED, TAG, "panel variant %d is not supported yet",
                        (int)panel_variant);
    bright_load();
    ESP_RETURN_ON_ERROR(backlight(0), TAG, "backlight");
    ESP_RETURN_ON_ERROR(start_panel(), TAG, "panel");
    for (size_t i = 0; i < (size_t)PANEL_W * PANEL_H; i++) frame[i] = PAPER;
    commit_rows(0, PANEL_H);
    const bool st7121 = panel_variant == TAB5_PANEL_ST7121;
    ESP_LOGI(TAG, "%s panel up, frame at %p, brightness %d/%d", st7121 ? "ST7121" : "ST7123", (void *)frame, bright, BRIGHT_MAX);
    esp_err_t shown = backlight(level_percent(bright));
    if (tab5_touch_start() != ESP_OK) ESP_LOGW(TAG, "no touch panel");
    return shown;
}

esp_err_t port_display_sleep(bool sleep)
{
    if (sleep == asleep || panel_variant == TAB5_PANEL_UNKNOWN) return ESP_OK;
    if (sleep) {
        ESP_RETURN_ON_ERROR(backlight(0), TAG, "backlight off");
        stop_panel();
    } else {
        ESP_RETURN_ON_ERROR(start_panel(), TAG, "panel");
        const e200_fb *fb = shown_fb;
        if (fb) {
            for (size_t i = 0; i < (size_t)PANEL_W * PANEL_H; i++) frame[i] = PAPER;
            e200_hal_display_flush(fb, (e200_rect){0, 0, (int16_t)fb->width, (int16_t)fb->height});
        }
        ESP_RETURN_ON_ERROR(backlight(level_percent(bright)), TAG, "backlight on");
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
    if (!panel) return -1;
    int level = bright + delta;
    if (level < 1) level = 1;
    if (level > BRIGHT_MAX) level = BRIGHT_MAX;
    if (level != bright) {
        bright = level;
        if (!asleep && backlight(level_percent(bright)) != ESP_OK) ESP_LOGW(TAG, "backlight not set");
        bright_save();
        ESP_LOGI(TAG, "brightness %d/%d", bright, BRIGHT_MAX);
    }
    return bright;
}

/* For the latency trace, as on the CoreS3-SE: the key waiting for its
 * screen update. When several keys share a flush, the first one is timed. */
static const char *trace_name;
static int64_t trace_arrived;
static int64_t last_flush_us; /* of the last flush, 0 when nothing was drawn */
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
         * tools/ime_bench.py and tools/font_bench.py. */
        printf("[e200-lat] %s: %lld us to the end of the flush; flush %lld us, %d rows\n",
               trace_name, (long long)(esp_timer_get_time() - trace_arrived),
               (long long)last_flush_us, last_flush_rows);
        trace_name = NULL;
    }
}

/* Logical (x, y) is shown at native column 2y and row PANEL_H - 2 - 2x
 * (checked by eye, 2026-12-05), each as a 2x2 block; turned 180 degrees,
 * (x, y) is shown where (LOGICAL_W - 1 - x, LOGICAL_H - 1 - y) would be.
 * Walk x in the outer loop so that the writes run along a native row. */
static void flush(const e200_fb *fb, e200_rect dirty)
{
    shown_fb = fb;
    if (!frame) return;
    int x0 = dirty.x < 0 ? 0 : dirty.x, y0 = dirty.y < 0 ? 0 : dirty.y;
    int x1 = dirty.x + dirty.w, y1 = dirty.y + dirty.h;
    if (x1 > fb->width) x1 = fb->width;
    if (y1 > fb->height) y1 = fb->height;
    if (x1 > LOGICAL_W) x1 = LOGICAL_W;
    if (y1 > LOGICAL_H) y1 = LOGICAL_H;
    if (x1 <= x0 || y1 <= y0) return;
    const int64_t t0 = esp_timer_get_time();
    if (!shade_px[E200_SHADE_W])
        for (int i = 0; i < 4; i++) shade_px[i] = to565(e200_shade_color(i));
    const bool colour = fb->format == E200_FB_FORMAT_RGB565;
    const bool turned = rotation == 180;
    for (int x = x0; x < x1; x++) {
        const int tx = turned ? LOGICAL_W - 1 - x : x;
        uint16_t *top = frame + (size_t)(PANEL_H - 2 - 2 * tx) * PANEL_W;
        const size_t col = (size_t)(x >> 3);
        const unsigned shift = 7u - (unsigned)(x & 7);
        for (int y = y0; y < y1; y++) {
            uint16_t c;
            if (colour) {
                c = fb->rgb[(size_t)y * fb->width + (size_t)x];
            } else {
                const size_t at = (size_t)y * fb->stride + col;
                c = shade_px[((fb->hi[at] >> shift) & 1u) << 1 | ((fb->lo[at] >> shift) & 1u)];
            }
            uint16_t *p = top + 2 * (turned ? LOGICAL_H - 1 - y : y);
            p[0] = c;
            p[1] = c;
            p[PANEL_W] = c;
            p[PANEL_W + 1] = c;
        }
    }
    if (turned)
        commit_rows(2 * x0, 2 * x1);
    else
        commit_rows(PANEL_H - 2 * x1, PANEL_H - 2 * x0);
    last_flush_us = esp_timer_get_time() - t0;
    last_flush_rows = y1 - y0;
}

/* The next flush of the whole framebuffer draws all of it turned. */
int e200_hal_display_rotation(int degrees)
{
    if ((degrees == 0 || degrees == 180) && degrees != rotation) {
        rotation = degrees;
        ESP_LOGI(TAG, "rotation %d", rotation);
    }
    return rotation;
}

int tab5_display_rotation(void)
{
    return rotation;
}

/* The screen dump, in the form tools/device_screenshot.py reads (as on the
 * CoreS3-SE): the editor's framebuffer, one hex line per row, with a checksum. */
void port_display_dump(void)
{
    const e200_fb *fb = shown_fb;
    if (!fb) {
        printf("\n[e200-screen none: nothing shown yet]\n");
        fflush(stdout);
        return;
    }
    /* As on the CoreS3-SE: 2 bits a pixel, four to a byte, or RGB565
     * high byte first. */
    const bool colour = fb->format == E200_FB_FORMAT_RGB565;
    const size_t nbytes = colour ? (size_t)fb->width * 2 : ((size_t)fb->width + 3) / 4;
    static const char hex[] = "0123456789abcdef";
    static char line[2 * 2 * LOGICAL_W + 2];
    static uint8_t row[2 * LOGICAL_W];
    if (fb->width > LOGICAL_W) {
        printf("\n[e200-screen none: rows too wide]\n");
        fflush(stdout);
        return;
    }
    uint32_t sum = 2166136261u;
    printf("\n[e200-screen %d %d %d]\n", fb->width, fb->height, colour ? 16 : 2);
    for (int y = 0; y < fb->height; y++) {
        if (colour) {
            const uint16_t *px = fb->rgb + (size_t)y * fb->width;
            for (int x = 0; x < fb->width; x++) {
                row[2 * x] = (uint8_t)(px[x] >> 8);
                row[2 * x + 1] = (uint8_t)px[x];
            }
        } else {
            memset(row, 0, nbytes);
            for (int x = 0; x < fb->width; x++)
                row[x >> 2] |= (uint8_t)(e200_fb_get_shade(fb, x, y) << (6 - 2 * (x & 3)));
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
