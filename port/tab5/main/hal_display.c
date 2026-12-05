/* Panel bring-up after Espressif's m5stack_tab5 board support package
 * (Apache-2.0): the ST7123 unit, two lanes, the DPI timings the BSP uses. */
#include "hal_display.h"

#include "board.h"
#include "driver/ledc.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_ldo_regulator.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "st7121_init_data.h"
#include "st7123_init_data.h"

static const char *TAG = "tab5-display";

#define PANEL_W 720    /* native, portrait */
#define PANEL_H 1280
#define BACKLIGHT_GPIO 22
#define DSI_PHY_LDO_CHAN 3
#define DSI_PHY_LDO_MV 2500
#define DSI_LANE_MBPS 965
/* The Tab5 units: ST7123 (2025-10) and ST7121 (2026-04), told apart by the
 * touch controller's firmware byte (board.c); this unit is an ST7121. */
#define VBP 24
#define VPW 20
#define VFP 200

static uint16_t *frame;
static volatile uint32_t vsyncs;
static bool on_vsync(esp_lcd_panel_handle_t p, esp_lcd_dpi_panel_event_data_t *d, void *u)
{
    (void)p; (void)d; (void)u;
    vsyncs++;
    return false;
}
uint32_t tab5_display_vsyncs(void) { return vsyncs; }
static const uint16_t FG = 0x0000, BG = 0xFFFF;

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

esp_err_t tab5_display_init(void)
{
    ESP_RETURN_ON_ERROR(tab5_board_init(), TAG, "board");
    ESP_RETURN_ON_ERROR(backlight(0), TAG, "backlight");

    esp_ldo_channel_handle_t phy;
    esp_ldo_channel_config_t ldo = {.chan_id = DSI_PHY_LDO_CHAN, .voltage_mv = DSI_PHY_LDO_MV};
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo, &phy), TAG, "DSI PHY supply");

    esp_lcd_dsi_bus_handle_t dsi;
    esp_lcd_dsi_bus_config_t bc = {.bus_id = 0, .num_data_lanes = 2,
                                   .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
                                   .lane_bit_rate_mbps = DSI_LANE_MBPS};
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bc, &dsi), TAG, "DSI bus");

    esp_lcd_panel_io_handle_t io;
    esp_lcd_dbi_io_config_t dbi = {.virtual_channel = 0, .lcd_cmd_bits = 8, .lcd_param_bits = 8};
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(dsi, &dbi, &io), TAG, "DBI");

    const esp_lcd_dpi_panel_config_t dpi = {
        .virtual_channel = 0,
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = 70,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 1,
        .video_timing = {.h_size = PANEL_W, .v_size = PANEL_H,
                         .hsync_back_porch = 40, .hsync_pulse_width = 2, .hsync_front_porch = 40,
                         .vsync_back_porch = VBP, .vsync_pulse_width = VPW, .vsync_front_porch = VFP},
    };
    const st7123_vendor_config_t vendor = {
        .init_cmds = disp_init_data_st7121,
        .init_cmds_size = sizeof disp_init_data_st7121 / sizeof disp_init_data_st7121[0],
        .mipi_config = {.dsi_bus = dsi, .dpi_config = &dpi},
    };
    const esp_lcd_panel_dev_config_t pc = {
        .reset_gpio_num = -1,                 /* LCD_EN on the expander is the reset */
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = (void *)&vendor,
    };
    esp_lcd_panel_handle_t panel;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7123(io, &pc, &panel), TAG, "panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "reset");
    esp_lcd_dpi_panel_event_callbacks_t cbs = {.on_vsync = on_vsync};
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_register_event_callbacks(panel, &cbs, NULL), TAG, "callbacks");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "init");
    esp_lcd_panel_invert_color(panel, false);
    esp_lcd_panel_mirror(panel, false, false);
    for (int i = 0; i < 4; i++) {
        static const uint8_t regs[] = {0x0A, 0x0B, 0x0C, 0x0D, 0x0F};
        uint8_t v[4] = {0};
        esp_err_t e = esp_lcd_panel_io_rx_param(io, regs[i], v, 1);
        ESP_LOGI(TAG, "panel reg %02x: %s %02x", regs[i], esp_err_to_name(e), v[0]);
    }
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(panel, 1, (void **)&frame), TAG, "frame");
    for (size_t i = 0; i < (size_t)PANEL_W * PANEL_H; i++) frame[i] = BG;
    tab5_display_commit();
    ESP_LOGI(TAG, "panel up, frame at %p", (void *)frame);
    {   /* diagnostic: red bars through the driver's own copy */
        static uint16_t line[PANEL_W * 16];
        for (int band = 0; band < PANEL_H / 16; band++) {
            uint16_t c = (band & 1) ? 0xF800 : 0x07E0;
            for (int i = 0; i < PANEL_W * 16; i++) line[i] = c;
            esp_lcd_panel_draw_bitmap(panel, 0, band * 16, PANEL_W, band * 16 + 16, line);
        }
    }
    return backlight(60);
}

void tab5_display_put(int x, int y, int on)
{
    /* landscape (x right, y down) to the portrait panel, 2x2 each: turned a
     * quarter clockwise, so the landscape top edge is the panel's right edge */
    uint16_t c = on ? FG : BG;
    int nx = PANEL_W - 2 - 2 * y, ny = 2 * x;
    uint16_t *p = frame + (size_t)ny * PANEL_W + nx;
    p[0] = c; p[1] = c; p[PANEL_W] = c; p[PANEL_W + 1] = c;
}

void tab5_display_commit(void)
{
    esp_err_t e = esp_cache_msync(frame, (size_t)PANEL_W * PANEL_H * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    if (e != ESP_OK) ESP_LOGE(TAG, "cache write-back: %s", esp_err_to_name(e));
}
