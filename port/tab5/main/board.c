#include <time.h>
#include "board.h"

#include "port.h"

#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "tab5-board";

/* PI4IOE5V6408 registers */
#define REG_DIR     0x03   /* 1 = output */
#define REG_OUT     0x05
#define REG_HIZ     0x07   /* 1 = output off (high impedance) */
#define REG_PULLEN  0x0B
#define REG_PULLSEL 0x0D   /* 1 = pull-up */

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t xdev[2];
static const uint8_t xaddr[2] = {0x43, 0x44};

esp_err_t tab5_i2c(i2c_master_bus_handle_t *out)
{
    if (!bus) {
        i2c_master_bus_config_t bc = {
            .clk_source = I2C_CLK_SRC_DEFAULT, .i2c_port = I2C_NUM_0,
            .scl_io_num = 32, .sda_io_num = 31, .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        esp_err_t e = i2c_new_master_bus(&bc, &bus);
        if (e != ESP_OK) return e;
    }
    *out = bus;
    return ESP_OK;
}

static esp_err_t xdevice(int x)
{
    if (xdev[x]) return ESP_OK;
    i2c_master_bus_handle_t b;
    esp_err_t e = tab5_i2c(&b);
    if (e != ESP_OK) return e;
    i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                               .device_address = xaddr[x], .scl_speed_hz = 100000};
    return i2c_master_bus_add_device(b, &cfg, &xdev[x]);
}

static esp_err_t rmw(int x, uint8_t reg, uint8_t mask, bool set)
{
    esp_err_t e = xdevice(x);
    if (e != ESP_OK) return e;
    uint8_t v;
    e = i2c_master_transmit_receive(xdev[x], &reg, 1, &v, 1, 100);
    if (e != ESP_OK) return e;
    v = set ? (uint8_t)(v | mask) : (uint8_t)(v & ~mask);
    uint8_t w[2] = {reg, v};
    return i2c_master_transmit(xdev[x], w, 2, 100);
}

esp_err_t tab5_x_set(int x, int bit, bool level)
{
    uint8_t m = (uint8_t)(1u << bit);
    esp_err_t e = rmw(x, REG_OUT, m, level);       /* the level first, then drive it */
    if (e == ESP_OK) e = rmw(x, REG_HIZ, m, false);
    if (e == ESP_OK) e = rmw(x, REG_DIR, m, true);
    return e;
}

esp_err_t tab5_x_release(int x, int bit)
{
    uint8_t m = (uint8_t)(1u << bit);
    esp_err_t e = rmw(x, REG_DIR, m, false);
    if (e == ESP_OK) e = rmw(x, REG_PULLSEL, m, true);
    if (e == ESP_OK) e = rmw(x, REG_PULLEN, m, true);
    return e;
}

esp_err_t tab5_board_init(void)
{
    /* The BSP's order: LCD_EN released as an input with its pull-up (M5Stack's
     * note says it is never to be driven high), the touch controller (the same
     * chip as the panel's) on, and a wait before either is used. */
    esp_err_t e = tab5_x_release(0, TAB5_X1_LCD_EN);
    if (e == ESP_OK) e = tab5_x_set(0, TAB5_X1_TOUCH_EN, true);
    /* The ESP32-C6 (Wi-Fi) is powered from the second expander; esp_hosted
     * resets it itself (G15) when Wi-Fi starts. */
    if (e == ESP_OK) e = tab5_x_set(1, TAB5_X2_WLAN_PWR, true);
    vTaskDelay(pdMS_TO_TICKS(500));
    if (e != ESP_OK) ESP_LOGE(TAG, "expander: %s", esp_err_to_name(e));
    return e;
}

tab5_panel tab5_panel_variant(void)
{
    static tab5_panel variant = TAB5_PANEL_UNKNOWN;
    if (variant != TAB5_PANEL_UNKNOWN) return variant;
    i2c_master_bus_handle_t b;
    if (tab5_i2c(&b) != ESP_OK) return variant;
    if (i2c_master_probe(b, 0x55, 100) == ESP_OK) {
        i2c_master_dev_handle_t t;
        i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x55, .scl_speed_hz = 100000};
        if (i2c_master_bus_add_device(b, &cfg, &t) != ESP_OK) return variant;
        const uint8_t reg[2] = {0x00, 0x00};
        uint8_t fw = 0;
        esp_err_t e = i2c_master_transmit_receive(t, reg, 2, &fw, 1, 100);
        i2c_master_bus_rm_device(t);
        if (e == ESP_OK) variant = fw == 3 ? TAB5_PANEL_ST7123 : fw == 1 ? TAB5_PANEL_ST7121 : TAB5_PANEL_UNKNOWN;
        ESP_LOGI(TAG, "touch 0x55 firmware byte %u", fw);
    } else if (i2c_master_probe(b, 0x14, 100) == ESP_OK) {
        variant = TAB5_PANEL_ILI9881C;
    }
    return variant;
}

/* ---- what the shared port code asks of a board (port.h) ---- */

esp_err_t port_board_init(void)
{
    tab5_survey_early();
    return tab5_board_init();
}

/* The Tab5 Keyboard is on Ext Port1: SDA G0, SCL G1, its interrupt G50
 * (CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO), a bus of its own so that its
 * polling never meets the expanders' traffic. Its 5 V is EXT5V_EN; the
 * Tab5 Keyboard works on 3.3 V, not on EXT5V (checked 2026-12-06;
 * docs/dev/hardware/Port-Tab5.md, "Keyboard"). */
esp_err_t port_keyboard_bus(i2c_master_bus_handle_t *out, const char **where)
{
    static i2c_master_bus_handle_t kbus;
    if (!kbus) {
        esp_err_t e = tab5_x_set(0, TAB5_X1_EXT5V, true);
        if (e != ESP_OK) return e;
        i2c_master_bus_config_t bc = {
            .clk_source = I2C_CLK_SRC_DEFAULT, .i2c_port = I2C_NUM_1,
            .scl_io_num = 1, .sda_io_num = 0, .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        e = i2c_new_master_bus(&bc, &kbus);
        if (e != ESP_OK) return e;
    }
    *out = kbus;
    *where = "Ext Port1 (SDA G0, SCL G1)";
    return ESP_OK;
}

/* The card's supply is not switchable from the expanders as far as known (check). */
esp_err_t port_sd_power(bool on)
{
    (void)on;
    return ESP_ERR_NOT_SUPPORTED;
}

/* The RX8130CE at 0x32 keeps the time (BCD, registers 0x10-0x16: second,
 * minute, hour, weekday bit, day, month, year since 2000) as UTC; its flag
 * register 0x1D has VLF (bit 1) set when the backup supply failed. */
#define RTC_ADDR 0x32

static i2c_master_dev_handle_t rtc_dev(void)
{
    static i2c_master_dev_handle_t dev;
    if (dev) return dev;
    i2c_master_bus_handle_t b;
    if (tab5_i2c(&b) != ESP_OK) return NULL;
    i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = RTC_ADDR,
                               .scl_speed_hz = 100000};
    if (i2c_master_bus_add_device(b, &cfg, &dev) != ESP_OK) dev = NULL;
    return dev;
}

static uint8_t bcd2bin(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 15)); }
static uint8_t bin2bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

esp_err_t port_rtc_read(int64_t *unix_s)
{
    i2c_master_dev_handle_t d = rtc_dev();
    if (!d) return ESP_ERR_NOT_FOUND;
    uint8_t reg = 0x1D, flag = 0;
    esp_err_t e = i2c_master_transmit_receive(d, &reg, 1, &flag, 1, 100);
    if (e != ESP_OK) return e;
    if (flag & 0x02) return ESP_ERR_INVALID_STATE;
    uint8_t r = 0x10, t[7];
    e = i2c_master_transmit_receive(d, &r, 1, t, sizeof t, 100);
    if (e != ESP_OK) return e;
    struct tm tm = {
        .tm_sec = bcd2bin(t[0] & 0x7F), .tm_min = bcd2bin(t[1] & 0x7F),
        .tm_hour = bcd2bin(t[2] & 0x3F), .tm_mday = bcd2bin(t[4] & 0x3F),
        .tm_mon = bcd2bin(t[5] & 0x1F) - 1, .tm_year = 100 + bcd2bin(t[6]),
    };
    if (tm.tm_mon < 0 || tm.tm_mon > 11 || tm.tm_mday < 1 || tm.tm_mday > 31) return ESP_ERR_INVALID_STATE;
    *unix_s = (int64_t)timegm(&tm);
    return ESP_OK;
}

esp_err_t port_rtc_write(int64_t unix_s)
{
    i2c_master_dev_handle_t d = rtc_dev();
    if (!d) return ESP_ERR_NOT_FOUND;
    time_t tt = (time_t)unix_s;
    struct tm tm;
    gmtime_r(&tt, &tm);
    if (tm.tm_year < 100 || tm.tm_year > 199) return ESP_ERR_INVALID_ARG;
    const uint8_t w[8] = {0x10, bin2bcd(tm.tm_sec), bin2bcd(tm.tm_min), bin2bcd(tm.tm_hour),
                          (uint8_t)(1u << tm.tm_wday), bin2bcd(tm.tm_mday),
                          bin2bcd(tm.tm_mon + 1), bin2bcd(tm.tm_year - 100)};
    esp_err_t e = i2c_master_transmit(d, w, sizeof w, 100);
    if (e != ESP_OK) return e;
    const uint8_t clear[2] = {0x1D, 0x00}; /* the time is good again */
    return i2c_master_transmit(d, clear, 2, 100);
}

/* ---- The microphones (ES7210 and I2S) ---------------------------------------- */

/* The ES7210 (0x40 on the main I2C bus) takes MCLK on G30, BCLK on G27 and
 * WS on G29 from the P4 and gives its data on G28 (G26 is the ES8388's data
 * in). Its inputs 1 and 2 are the two microphones, sent as the left and right
 * of a 16-bit I2S stream; the register values are those of the CoreS3's
 * ES7210 (M5Unified's), as the chip is the same. */
#define ES7210_ADDR 0x40
#define MIC_MCLK 30
#define MIC_BCLK 27
#define MIC_WS   29
#define MIC_DIN  28
/* Stereo frames read at a time: 20 ms at 16 kHz. */
#define MIC_FRAMES 320

static i2s_chan_handle_t mic_rx;
static i2c_master_dev_handle_t es7210;
static int16_t *mic_buf; /* MIC_FRAMES stereo frames, in PSRAM */
static volatile uint32_t mic_overflows;
static uint32_t mic_frames_read;
static int64_t mic_started_us;

static bool mic_overflow(i2s_chan_handle_t h, i2s_event_data_t *e, void *ctx)
{
    (void)h;
    (void)e;
    (void)ctx;
    mic_overflows++;
    return false;
}

static esp_err_t es7210_setup(void)
{
    static const uint8_t regs[][2] = {
        {0x00, 0xFF}, /* reset */
        {0x00, 0x41}, {0x01, 0x1f}, {0x06, 0x00}, {0x07, 0x20}, {0x08, 0x10}, {0x09, 0x30},
        {0x0A, 0x30}, {0x20, 0x0a}, {0x21, 0x2a}, {0x22, 0x0a}, {0x23, 0x2a}, {0x02, 0xC1},
        {0x04, 0x01}, {0x05, 0x00}, {0x11, 0x60}, /* 16-bit I2S */
        {0x40, 0x42}, {0x41, 0x70}, {0x42, 0x70}, /* analog on, mic bias */
        {0x43, 0x1B}, {0x44, 0x1B}, {0x45, 0x00}, {0x46, 0x00}, /* gains: mics 1 and 2 */
        {0x47, 0x00}, {0x48, 0x00}, {0x49, 0x00}, {0x4A, 0x00},
        {0x4B, 0x00}, {0x4C, 0xFF}, /* mics 1 and 2 powered, 3 and 4 down */
        {0x01, 0x14},
    };
    for (size_t i = 0; i < sizeof regs / sizeof regs[0]; i++) {
        const uint8_t w[2] = {regs[i][0], regs[i][1]};
        esp_err_t e = i2c_master_transmit(es7210, w, 2, 100);
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "ES7210 register 0x%02x: %s", w[0], esp_err_to_name(e));
            return e;
        }
    }
    return ESP_OK;
}

esp_err_t port_mic_start(int rate)
{
    if (mic_rx) return ESP_ERR_INVALID_STATE;
    if (!es7210) {
        i2c_master_bus_handle_t b;
        esp_err_t e = tab5_i2c(&b);
        if (e != ESP_OK) return e;
        if (i2c_master_probe(b, ES7210_ADDR, 100) != ESP_OK) return ESP_ERR_NOT_FOUND;
        const i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                         .device_address = ES7210_ADDR, .scl_speed_hz = 100000};
        e = i2c_master_bus_add_device(b, &cfg, &es7210);
        if (e != ESP_OK) return e;
    }
    if (!mic_buf) {
        mic_buf = heap_caps_malloc(MIC_FRAMES * 2 * sizeof *mic_buf, MALLOC_CAP_SPIRAM);
        if (!mic_buf) return ESP_ERR_NO_MEM;
    }
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    cc.dma_desc_num = 16;
    cc.dma_frame_num = 240;
    esp_err_t err = i2s_new_channel(&cc, NULL, &mic_rx);
    if (err != ESP_OK) return err;
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = MIC_MCLK, .bclk = MIC_BCLK, .ws = MIC_WS, .dout = I2S_GPIO_UNUSED,
                     .din = MIC_DIN},
    };
    err = i2s_channel_init_std_mode(mic_rx, &sc);
    const i2s_event_callbacks_t cbs = {.on_recv_q_ovf = mic_overflow};
    if (err == ESP_OK) err = i2s_channel_register_event_callback(mic_rx, &cbs, NULL);
    mic_overflows = 0;
    mic_frames_read = 0;
    mic_started_us = esp_timer_get_time();
    if (err == ESP_OK) err = i2s_channel_enable(mic_rx);
    /* The ES7210 is set up once its clocks run. */
    if (err == ESP_OK) err = es7210_setup();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "microphone: %s", esp_err_to_name(err));
        port_mic_stop();
    }
    return err;
}

int port_mic_read(int16_t *buf, size_t n, int timeout_ms)
{
    if (!mic_rx) return -1;
    if (n > MIC_FRAMES) n = MIC_FRAMES;
    size_t got = 0;
    esp_err_t err = i2s_channel_read(mic_rx, mic_buf, n * 2 * sizeof *mic_buf, &got,
                                     (uint32_t)timeout_ms);
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT) return -1;
    size_t frames = got / (2 * sizeof *mic_buf);
    mic_frames_read += (uint32_t)frames;
    /* Both microphones together: their sum, held within range. */
    for (size_t i = 0; i < frames; i++) {
        int v = (int)mic_buf[2 * i] + (int)mic_buf[2 * i + 1];
        buf[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return (int)frames;
}

void port_mic_stop(void)
{
    if (es7210) {
        const uint8_t reset[2] = {0x00, 0xFF}; /* the ADC stops */
        i2c_master_transmit(es7210, reset, 2, 100);
    }
    if (mic_rx) {
        ESP_LOGI(TAG, "microphone: %lu frames read in %lld ms, %lu DMA overflows",
                 (unsigned long)mic_frames_read, (long long)((esp_timer_get_time() - mic_started_us) / 1000),
                 (unsigned long)mic_overflows);
        i2s_channel_disable(mic_rx);
        i2s_del_channel(mic_rx);
        mic_rx = NULL;
    }
}

/* The INA226 at 0x41 measures the battery: bus voltage (register 2, 1.25 mV
 * per step), shunt voltage (register 1, 2.5 uV per step; its sign tells the
 * direction of the current). The charge is taken from the voltage alone,
 * 3.3 V empty to 4.2 V full, which is rough. */
int port_battery(bool *charging)
{
    static i2c_master_dev_handle_t dev;
    *charging = false;
    if (!dev) {
        i2c_master_bus_handle_t b;
        if (tab5_i2c(&b) != ESP_OK) return -1;
        i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x41,
                                   .scl_speed_hz = 100000};
        if (i2c_master_bus_add_device(b, &cfg, &dev) != ESP_OK) { dev = NULL; return -1; }
    }
    uint8_t reg = 0x02, v[2], sreg = 0x01, sh[2];
    esp_err_t e = i2c_master_transmit_receive(dev, &reg, 1, v, 2, 100);
    if (e == ESP_OK) e = i2c_master_transmit_receive(dev, &sreg, 1, sh, 2, 100);
    if (e != ESP_OK) {
        static bool failed;
        if (!failed) ESP_LOGW(TAG, "battery gauge (INA226 0x41): %s", esp_err_to_name(e));
        failed = true;
        return -1;
    }
    int mv = ((v[0] << 8) | v[1]) * 125 / 100;
    int shunt = (int16_t)((sh[0] << 8) | sh[1]);
    static bool logged;
    if (!logged) {
        logged = true;
        ESP_LOGI(TAG, "battery: %d mV, shunt %d steps", mv, shunt);
    }
    if (mv < 2500) return -1; /* no battery */
    *charging = shunt < -4; /* polarity to be checked against the charger */
    int pct = (mv - 3300) * 100 / (4200 - 3300);
    return pct < 0 ? 0 : pct > 100 ? 100 : pct;
}

bool port_power_key_pressed(void)
{
    return false;
}

esp_err_t port_rails_off(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t port_pmic_off(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

/* The display scans out of PSRAM through the cache, which a flash write
 * freezes: the glass flashed blue at every app switch and after typing. */
bool port_state_on_card(void)
{
    return true;
}
