/* CoreS3-SE power and I/O start-up on the internal I2C bus (SDA G12,
 * SCL G11): the AXP2101 PMIC (0x34) switches on the LDOs that feed the LCD
 * and the SD slot, and the AW9523B expander (0x58) drives the LCD reset
 * (P1_1) among other lines. The register values follow M5GFX's CoreS3
 * start-up for a board powered from USB (BUS_OUT and the 5 V boost are left
 * off; 13h switches them on for a USB keyboard). */
#include <time.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "port.h"

static const char *TAG = "board";

#define I2C_SDA       12
#define I2C_SCL       11
#define I2C_HZ        400000
#define I2C_TIMEOUT   50 /* ms */
#define AXP2101_ADDR  0x34
#define AW9523B_ADDR  0x58
#define BM8563_ADDR   0x51 /* the RTC, PCF8563's registers */
#define ES7210_ADDR   0x40 /* the microphones' ADC */
#define AW88298_ADDR  0x36 /* the speaker's amplifier */
#define TOUCH_ADDR    0x38 /* FT6336U */
#define TOUCH_POWER   0xA5 /* power mode: 3 hibernate, left only by its reset */
#define TOUCH_HIBERNATE 0x03

/* AXP2101 registers. */
#define AXP_CHIP_ID      0x03 /* reads 0x4A */
#define AXP_DCDC_PROTECT 0x23 /* low bits: shut down on DCDC under-voltage */
#define AXP_LDO_ON       0x90 /* bit 7 DLDO1 (backlight), bits 0-5 ALDO1-4, BLDO1-2 */
#define AXP_ALDO4_ON     0x08 /* in AXP_LDO_ON: the SD slot's supply */
#define AXP_ALDO3_V      0x94
#define AXP_ALDO4_V      0x95
#define AXP_DLDO1_V      0x99 /* 0.5 V + 0.1 V per step */
#define AXP_COMMON       0x10 /* bit 0: power off now */
#define AXP_IRQ_STATUS1  0x49 /* bit 3 power key short press, bit 2 long; write 1 to clear */
#define AXP_KEY_SHORT    0x08
#define AXP_KEY_BITS     0x0C
#define AXP_STATUS1      0x00 /* bit 3: a battery is connected */
#define AXP_STATUS2      0x01 /* bits 6-5: 01 charging, 10 discharging, 00 standby */
#define AXP_GAUGE_CTRL   0x18 /* bit 3: the fuel gauge on */
#define AXP_BAT_PERCENT  0xA4 /* the fuel gauge's charge, 0-100 */

/* AW9523B registers. */
#define AW_OUT_P0   0x02
#define AW_OUT_P1   0x03
#define AW_DIR_P0   0x04 /* a set bit is an input */
#define AW_DIR_P1   0x05
#define AW_ID       0x10 /* reads 0x23 */
#define AW_GCR      0x11 /* bit 4: port 0 push-pull */
#define AW_MODE_P0  0x12 /* a set bit is GPIO mode rather than LED drive */
#define AW_MODE_P1  0x13
#define AW_LCD_RST  0x02 /* P1_1 */

/* Port A, the keyboard's bus (port_keyboard_bus). */
#define PORTA_SDA     2
#define PORTA_SCL     1

static i2c_master_bus_handle_t bus, porta;
static i2c_master_dev_handle_t axp, aw, rtc, es7210, aw88298;

static esp_err_t reg_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t b[2] = {reg, value};
    return i2c_master_transmit(dev, b, sizeof b, I2C_TIMEOUT);
}

static esp_err_t reg_read(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *value)
{
    return i2c_master_transmit_receive(dev, &reg, 1, value, 1, I2C_TIMEOUT);
}

/* Set the bits in `on` and clear those in `off`. */
static esp_err_t reg_update(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t on, uint8_t off)
{
    uint8_t v;
    ESP_RETURN_ON_ERROR(reg_read(dev, reg, &v), TAG, "read 0x%02x", reg);
    return reg_write(dev, reg, (uint8_t)((v | on) & ~off));
}

static esp_err_t add_device(uint16_t addr, i2c_master_dev_handle_t *dev)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = I2C_HZ,
    };
    return i2c_master_bus_add_device(bus, &cfg, dev);
}

esp_err_t port_board_init(void)
{
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = -1,
        .sda_io_num = I2C_SDA,
        .scl_io_num = I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &bus), TAG, "I2C bus");
    /* Kept as they are through light sleep (power.c), not floated. */
    gpio_sleep_sel_dis(I2C_SDA);
    gpio_sleep_sel_dis(I2C_SCL);
    ESP_RETURN_ON_ERROR(add_device(AXP2101_ADDR, &axp), TAG, "AXP2101");
    ESP_RETURN_ON_ERROR(add_device(AW9523B_ADDR, &aw), TAG, "AW9523B");
    if (add_device(BM8563_ADDR, &rtc) != ESP_OK) rtc = NULL; /* the clock is not essential */

    uint8_t axp_id = 0, aw_id = 0;
    ESP_RETURN_ON_ERROR(reg_read(axp, AXP_CHIP_ID, &axp_id), TAG, "AXP2101 does not answer");
    ESP_RETURN_ON_ERROR(reg_read(aw, AW_ID, &aw_id), TAG, "AW9523B does not answer");
    ESP_LOGI(TAG, "AXP2101 id 0x%02x, AW9523B id 0x%02x", axp_id, aw_id);

    /* The speaker's amplifier through its reset (P0_2, released below), off
     * as after power-on: it keeps its state over a reset of the ESP32, so
     * after a crash while something played it is still on. */
    ESP_RETURN_ON_ERROR(reg_update(aw, AW_OUT_P0, 0, 0x04), TAG, "AW P0");
    vTaskDelay(pdMS_TO_TICKS(2) + 1);

    /* A dip on a DCDC rail must not latch the PMIC off. */
    ESP_RETURN_ON_ERROR(reg_update(axp, AXP_DCDC_PROTECT, 0, 0x1F), TAG, "AXP protect");

    /* Expander: outputs high where M5GFX sets them (P0_0, P0_2, P1_0 and
     * the LCD reset P1_1, which releases the panel), P0_3/P0_4 and
     * P1_2/P1_3 inputs, port 0 push-pull, every pin in GPIO mode. */
    ESP_RETURN_ON_ERROR(reg_update(aw, AW_OUT_P0, 0x05, 0), TAG, "AW P0");
    ESP_RETURN_ON_ERROR(reg_update(aw, AW_OUT_P1, 0x03, 0), TAG, "AW P1");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_DIR_P0, 0x18), TAG, "AW dir P0");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_DIR_P1, 0x0C), TAG, "AW dir P1");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_GCR, 0x10), TAG, "AW GCR");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_MODE_P0, 0xFF), TAG, "AW mode P0");
    ESP_RETURN_ON_ERROR(reg_write(aw, AW_MODE_P1, 0xFF), TAG, "AW mode P1");

    /* ALDO1-4 and BLDO1-2 on, ALDO3 and ALDO4 at 3.3 V; DLDO1, the
     * backlight, stays off until the panel shows something. */
    ESP_RETURN_ON_ERROR(reg_write(axp, AXP_LDO_ON, 0x3F), TAG, "AXP LDOs");
    ESP_RETURN_ON_ERROR(reg_write(axp, AXP_ALDO3_V, 28), TAG, "AXP ALDO3");
    ESP_RETURN_ON_ERROR(reg_write(axp, AXP_ALDO4_V, 28), TAG, "AXP ALDO4");
    /* The fuel gauge, for the battery's charge (on by default; made sure). */
    ESP_RETURN_ON_ERROR(reg_update(axp, AXP_GAUGE_CTRL, 0x08, 0), TAG, "AXP gauge");
    return ESP_OK;
}

/* ---- The RTC (BM8563) ------------------------------------------------------ */

/* BM8563 registers: 0x02 seconds (bit 7 VL: the time was lost), minutes,
 * hours, day, weekday, 0x07 month (bit 7: century), 0x08 year, all BCD.
 * The clock is kept in UTC. */
#define RTC_SECONDS 0x02
#define RTC_VL      0x80

static int from_bcd(uint8_t v)
{
    return (v >> 4) * 10 + (v & 0x0F);
}

static uint8_t to_bcd(int v)
{
    return (uint8_t)(((v / 10) << 4) | (v % 10));
}

/* Days since 1970-01-01 of a civil date (Howard Hinnant's algorithm), so
 * that no time zone is involved. */
static int64_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

esp_err_t port_rtc_read(int64_t *unix_s)
{
    if (!rtc) return ESP_ERR_NOT_SUPPORTED;
    uint8_t reg = RTC_SECONDS, b[7];
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(rtc, &reg, 1, b, sizeof b, I2C_TIMEOUT), TAG,
                        "RTC read");
    if (b[0] & RTC_VL) return ESP_ERR_INVALID_STATE;
    int sec = from_bcd(b[0] & 0x7F), min = from_bcd(b[1] & 0x7F), hour = from_bcd(b[2] & 0x3F);
    int day = from_bcd(b[3] & 0x3F), mon = from_bcd(b[5] & 0x1F);
    int year = (b[5] & 0x80 ? 1900 : 2000) + from_bcd(b[6]);
    if (sec > 59 || min > 59 || hour > 23 || day < 1 || day > 31 || mon < 1 || mon > 12)
        return ESP_ERR_INVALID_STATE;
    *unix_s = days_from_civil(year, mon, day) * 86400 + hour * 3600 + min * 60 + sec;
    return ESP_OK;
}

esp_err_t port_rtc_write(int64_t unix_s)
{
    if (!rtc) return ESP_ERR_NOT_SUPPORTED;
    time_t t = (time_t)unix_s;
    struct tm tm;
    if (!gmtime_r(&t, &tm) || tm.tm_year < 100 || tm.tm_year > 199) return ESP_ERR_INVALID_ARG;
    const uint8_t b[8] = {
        RTC_SECONDS, to_bcd(tm.tm_sec), to_bcd(tm.tm_min), to_bcd(tm.tm_hour),
        to_bcd(tm.tm_mday), (uint8_t)tm.tm_wday, to_bcd(tm.tm_mon + 1), to_bcd(tm.tm_year - 100),
    };
    return i2c_master_transmit(rtc, b, sizeof b, I2C_TIMEOUT); /* VL is cleared with the seconds */
}

/* ---- The microphones (ES7210 and I2S) ---------------------------------------- */

/* The two microphones under the screen go to the ES7210's inputs 1 and 2,
 * which it sends as the left and right of a 16-bit I2S stream; the chip
 * takes MCLK on G0, BCLK on G34, WS on G33 and gives its data on G14. The
 * register values are M5Unified's for this board (the CoreS3 and the SE
 * alike). On the PPK2 bench G0 also goes to the XIAO, which lets it float
 * except while it restarts the board into the ROM loader. */
#define MIC_MCLK 0
#define MIC_BCLK 34
#define MIC_WS   33
#define MIC_DIN  14
/* Stereo frames read at a time: 20 ms at 16 kHz. */
#define MIC_FRAMES 320

static i2s_chan_handle_t mic_rx;
static int16_t *mic_buf; /* MIC_FRAMES stereo frames, in PSRAM */
/* DMA buffers that overflowed because nobody read them in time (samples
 * lost), and the frames read, for the log at the end. */
static volatile uint32_t mic_overflows;
static uint32_t mic_frames_read;
static int64_t mic_started_us;

static IRAM_ATTR bool mic_overflow(i2s_chan_handle_t h, i2s_event_data_t *e, void *ctx)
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
    for (size_t i = 0; i < sizeof regs / sizeof regs[0]; i++)
        ESP_RETURN_ON_ERROR(reg_write(es7210, regs[i][0], regs[i][1]), TAG, "ES7210 0x%02x",
                            regs[i][0]);
    return ESP_OK;
}

esp_err_t port_mic_start(int rate)
{
    if (mic_rx) return ESP_ERR_INVALID_STATE;
    if (!es7210) {
        if (!bus || i2c_master_probe(bus, ES7210_ADDR, I2C_TIMEOUT) != ESP_OK)
            return ESP_ERR_NOT_FOUND;
        ESP_RETURN_ON_ERROR(add_device(ES7210_ADDR, &es7210), TAG, "ES7210");
    }
    if (!mic_buf) {
        mic_buf = heap_caps_malloc(MIC_FRAMES * 2 * sizeof *mic_buf, MALLOC_CAP_SPIRAM);
        if (!mic_buf) return ESP_ERR_NO_MEM;
    }
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    cc.dma_desc_num = 6;
    cc.dma_frame_num = 240; /* 6 x 240 x 4 bytes = 5.6 KB of DMA memory */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, NULL, &mic_rx), TAG, "I2S channel");
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = MIC_MCLK, .bclk = MIC_BCLK, .ws = MIC_WS, .dout = I2S_GPIO_UNUSED,
                     .din = MIC_DIN},
    };
    esp_err_t err = i2s_channel_init_std_mode(mic_rx, &sc);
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
    /* Both microphones together: their sum, as M5Unified's gain of 2 for
     * this board does, held within range. */
    for (size_t i = 0; i < frames; i++) {
        int v = (int)mic_buf[2 * i] + (int)mic_buf[2 * i + 1];
        buf[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return (int)frames;
}

void port_mic_stop(void)
{
    if (es7210) reg_write(es7210, 0x00, 0xFF); /* reset: the ADC stops */
    if (mic_rx) {
        ESP_LOGI(TAG, "microphone: %lu frames read in %lld ms, %lu DMA overflows",
                 (unsigned long)mic_frames_read, (long long)((esp_timer_get_time() - mic_started_us) / 1000),
                 (unsigned long)mic_overflows);
        i2s_channel_disable(mic_rx);
        i2s_del_channel(mic_rx);
        mic_rx = NULL;
    }
}

/* ---- The speaker (AW88298 on the same I2S clocks) ---------------------------- */

/* The amplifier takes its data on G13. Its registers are 16 bits wide, the
 * high byte first; the values are those M5Unified and Espressif's codec
 * driver use for this board: the boost converter off, so the amplifier runs
 * from the board's 5 V, the digital volume at 0 dB (the volume is set in
 * the samples, hal_audio.c), 16-bit I2S with 32 bit clocks a frame. Its
 * reset (AW9523B P0_2) is released at start-up. */
#define AMP_SYSCTRL  0x04 /* bit 6 I2S on, bit 1 amplifier off, bit 0 all off */
#define AMP_SYSCTRL2 0x05
#define AMP_I2SCTRL  0x06 /* low four bits: the sample rate */
#define AMP_VOLUME   0x0C
#define AMP_BOOST    0x61
#define AMP_ON       0x4040
#define AMP_OFF      0x4003

static esp_err_t amp_write(uint8_t reg, uint16_t v)
{
    const uint8_t b[3] = {reg, (uint8_t)(v >> 8), (uint8_t)v};
    return i2c_master_transmit(aw88298, b, sizeof b, I2C_TIMEOUT);
}

const port_speaker_pins *port_speaker(void)
{
    static const port_speaker_pins pins = {.mclk = MIC_MCLK, .bclk = MIC_BCLK, .ws = MIC_WS,
                                           .dout = 13};
    return &pins;
}

esp_err_t port_speaker_on(int rate)
{
    static const int rates[] = {8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000};
    uint16_t idx = 0;
    while (idx < 8 && rates[idx] < rate) idx++;
    if (!aw88298) ESP_RETURN_ON_ERROR(add_device(AW88298_ADDR, &aw88298), TAG, "AW88298");
    ESP_RETURN_ON_ERROR(amp_write(AMP_BOOST, 0x0673), TAG, "AW88298 boost");
    ESP_RETURN_ON_ERROR(amp_write(AMP_I2SCTRL, (uint16_t)(0x14C0 | idx)), TAG, "AW88298 I2S");
    ESP_RETURN_ON_ERROR(amp_write(AMP_VOLUME, 0x0064), TAG, "AW88298 volume");
    ESP_RETURN_ON_ERROR(amp_write(AMP_SYSCTRL2, 0x0008), TAG, "AW88298 unmute");
    return amp_write(AMP_SYSCTRL, AMP_ON);
}

void port_speaker_off(void)
{
    if (aw88298 && amp_write(AMP_SYSCTRL, AMP_OFF) != ESP_OK)
        ESP_LOGW(TAG, "AW88298: not switched off");
}

int port_battery(bool *charging)
{
    uint8_t st1, st2, pct;
    *charging = false;
    if (!axp || reg_read(axp, AXP_STATUS1, &st1) != ESP_OK || !(st1 & 0x08)) return -1;
    if (reg_read(axp, AXP_BAT_PERCENT, &pct) != ESP_OK || pct > 100) return -1;
    if (reg_read(axp, AXP_STATUS2, &st2) == ESP_OK) *charging = ((st2 >> 5) & 0x03) == 0x01;
    return pct;
}

esp_err_t port_lcd_reset(void)
{
    if (!aw) return ESP_ERR_INVALID_STATE;
    ESP_RETURN_ON_ERROR(reg_update(aw, AW_OUT_P1, 0, AW_LCD_RST), TAG, "LCD reset low");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(reg_update(aw, AW_OUT_P1, AW_LCD_RST, 0), TAG, "LCD reset high");
    vTaskDelay(pdMS_TO_TICKS(120));
    return ESP_OK;
}

esp_err_t port_sd_power(bool on)
{
    if (!axp) return ESP_ERR_INVALID_STATE;
    return on ? reg_update(axp, AXP_LDO_ON, AXP_ALDO4_ON, 0)
              : reg_update(axp, AXP_LDO_ON, 0, AXP_ALDO4_ON);
}

/* The AXP2101 latches presses of the power key in its interrupt status,
 * with or without its IRQ pin enabled, and the pin reaches no GPIO on this
 * board: the status is read here instead. */
bool port_power_key_pressed(void)
{
    uint8_t v;
    if (!axp || reg_read(axp, AXP_IRQ_STATUS1, &v) != ESP_OK) return false;
    if (!(v & AXP_KEY_BITS)) return false;
    reg_write(axp, AXP_IRQ_STATUS1, v & AXP_KEY_BITS);
    return (v & AXP_KEY_SHORT) != 0;
}

esp_err_t port_rails_off(void)
{
    if (!axp) return ESP_ERR_INVALID_STATE;
    /* The touch controller is on the chip's own 3.3 V, which stays, and
     * scans for touches until told to hibernate: 0.8 mA at the 5 V input
     * in deep standby (4.9 mA to 4.1). Nothing reads it; its reset line
     * (the expander's P0_0) or a power cut would wake it. */
    i2c_master_dev_handle_t touch;
    if (i2c_master_probe(bus, TOUCH_ADDR, I2C_TIMEOUT) == ESP_OK &&
        add_device(TOUCH_ADDR, &touch) == ESP_OK) {
        esp_err_t err = reg_write(touch, TOUCH_POWER, TOUCH_HIBERNATE);
        if (err != ESP_OK) ESP_LOGW(TAG, "touch hibernate: %s", esp_err_to_name(err));
        i2c_master_bus_rm_device(touch);
    }

    /* Every LDO: the backlight, the SD slot and the rest that
     * port_board_init switches on. The chip's own 3.3 V (DCDC1) stays. */
    return reg_write(axp, AXP_LDO_ON, 0);
}

esp_err_t port_pmic_off(void)
{
    if (!axp) return ESP_ERR_INVALID_STATE;
    return reg_update(axp, AXP_COMMON, 0x01, 0);
}

esp_err_t port_backlight(uint8_t level)
{
    if (!axp) return ESP_ERR_INVALID_STATE;
    if (level == 0) return reg_update(axp, AXP_LDO_ON, 0, 0x80);
    /* M5GFX's scale: 1..255 maps to steps 20..28, about 2.5 V to 3.3 V;
     * below about 2.5 V the LEDs go dark. */
    uint8_t step = (uint8_t)((level + 641) >> 5);
    ESP_RETURN_ON_ERROR(reg_write(axp, AXP_DLDO1_V, step), TAG, "AXP DLDO1");
    return reg_update(axp, AXP_LDO_ON, 0x80, 0);
}

/* The keyboard is on Port A, a bus of its own: the internal bus's devices
 * are the board's, and loose wires there could upset the PMIC. */
esp_err_t port_keyboard_bus(i2c_master_bus_handle_t *out, const char **where)
{
    *where = "Port A";
    if (!porta) {
        const i2c_master_bus_config_t cfg = {
            .i2c_port = -1,
            .sda_io_num = PORTA_SDA,
            .scl_io_num = PORTA_SCL,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &porta), TAG, "Port A bus");
        /* Its pull-ups are the chip's own: keep them through light sleep
         * (power.c), which would otherwise float the pins. */
        gpio_sleep_sel_dis(PORTA_SDA);
        gpio_sleep_sel_dis(PORTA_SCL);
    }
    *out = porta;
    return ESP_OK;
}
