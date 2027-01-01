/* The microphones, the recording LED, and the codec kept asleep.
 *
 * Two ICS-43434 share one I2S line, 24 bits in 32-bit slots: the left one
 * faces the user above the screen, the right one the room at the lid's
 * edge. At the 16 kHz the core asks for they run in their low-power mode
 * (6.25 to 18.75 kHz). Their clocks stopped, they sleep.
 *
 * The red LED at the lid's edge is lit whenever the microphones run, for
 * memos and dictation as for long recordings.
 *
 * The NAU88C22 codec (speaker and headset) has no driver yet: it is reset
 * at start-up, which leaves all of it powered down. */
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "palmtop.h"
#include "port.h"

static const char *TAG = "audio";

#define CODEC_ADDR 0x1A
/* Stereo frames read at a time: 20 ms at 16 kHz. */
#define MIC_FRAMES 320
/* From a 32-bit slot to 16 bits: 16 would be no gain; each step less is
 * 6 dB. The microphones give -26 dBFS at 94 dB SPL, so speech at 60-65 dB
 * is near -57: 24 dB here. To be set by ear on the board. */
#define MIC_SHIFT 12

static i2s_chan_handle_t mic_rx;
static int32_t *mic_buf; /* MIC_FRAMES stereo frames, in PSRAM */
/* DMA buffers that overflowed because nobody read them in time (samples
 * lost), and the frames read, for the log at the end. */
static volatile uint32_t mic_overflows;
static uint32_t mic_frames_read;
static int64_t mic_started_us;

/* Low while nothing plays or records. */
static const int quiet[] = {PIN_MIC_BCLK, PIN_MIC_WS, PIN_CODEC_BCLK, PIN_CODEC_FS,
                            PIN_CODEC_TO, PIN_CODEC_MCLK, PIN_REC_LED};
#define QUIET (sizeof quiet / sizeof quiet[0])

esp_err_t audio_start(void)
{
    for (size_t i = 0; i < QUIET; i++) {
        gpio_hold_dis(quiet[i]); /* audio_standby */
        ESP_RETURN_ON_ERROR(board_output(quiet[i], 0), TAG, "G%d", quiet[i]);
    }
    return ESP_OK;
}

/* Left floating, the chips' inputs would draw current. */
void audio_standby(void)
{
    port_mic_stop();
    for (size_t i = 0; i < QUIET; i++) {
        gpio_set_level(quiet[i], 0);
        gpio_hold_en(quiet[i]);
    }
}

esp_err_t audio_codec_off(i2c_master_bus_handle_t bus)
{
    i2c_master_dev_handle_t dev;
    const i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                     .device_address = CODEC_ADDR, .scl_speed_hz = 100000};
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &dev), TAG, "codec");
    /* A write has 7 bits of register and 9 of data. Any write to register 0
     * resets the chip, which stays in reset until another register is
     * written (datasheet rev. 2.2, 6.2.3 and 6.9.11): here register 1, power
     * management 1, with its default, all off. */
    const uint8_t reset[2] = {0x00, 0x00};
    const uint8_t all_off[2] = {0x01 << 1, 0x00};
    esp_err_t err = i2c_master_transmit(dev, reset, sizeof reset, 100);
    if (err == ESP_OK) err = i2c_master_transmit(dev, all_off, sizeof all_off, 100);
    i2c_master_bus_rm_device(dev);
    return err;
}

static IRAM_ATTR bool mic_overflow(i2s_chan_handle_t h, i2s_event_data_t *e, void *ctx)
{
    (void)h;
    (void)e;
    (void)ctx;
    mic_overflows++;
    return false;
}

esp_err_t port_mic_start(int rate)
{
    if (mic_rx) return ESP_ERR_INVALID_STATE;
    if (!mic_buf) {
        mic_buf = heap_caps_malloc(MIC_FRAMES * 2 * sizeof *mic_buf, MALLOC_CAP_SPIRAM);
        if (!mic_buf) return ESP_ERR_NO_MEM;
    }
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    cc.dma_desc_num = 6;
    cc.dma_frame_num = 240; /* 6 x 240 x 8 bytes = 11.3 KB of DMA memory, 90 ms */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, NULL, &mic_rx), TAG, "I2S channel");
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                        I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = PIN_MIC_BCLK, .ws = PIN_MIC_WS,
                     .dout = I2S_GPIO_UNUSED, .din = PIN_MIC_DATA},
    };
    esp_err_t err = i2s_channel_init_std_mode(mic_rx, &sc);
    const i2s_event_callbacks_t cbs = {.on_recv_q_ovf = mic_overflow};
    if (err == ESP_OK) err = i2s_channel_register_event_callback(mic_rx, &cbs, NULL);
    mic_overflows = 0;
    mic_frames_read = 0;
    mic_started_us = esp_timer_get_time();
    if (err == ESP_OK) err = i2s_channel_enable(mic_rx);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "microphones: %s", esp_err_to_name(err));
        port_mic_stop();
        return err;
    }
    gpio_set_level(PIN_REC_LED, 1);
    return ESP_OK;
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
    /* Both microphones together, held within range. */
    for (size_t i = 0; i < frames; i++) {
        int32_t v = (mic_buf[2 * i] >> MIC_SHIFT) + (mic_buf[2 * i + 1] >> MIC_SHIFT);
        buf[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return (int)frames;
}

void port_mic_stop(void)
{
    gpio_set_level(PIN_REC_LED, 0);
    if (!mic_rx) return;
    ESP_LOGI(TAG, "microphones: %lu frames read in %lld ms, %lu DMA overflows",
             (unsigned long)mic_frames_read,
             (long long)((esp_timer_get_time() - mic_started_us) / 1000),
             (unsigned long)mic_overflows);
    i2s_channel_disable(mic_rx);
    i2s_del_channel(mic_rx);
    mic_rx = NULL;
    /* The driver lets the pins go; low, the microphones sleep. */
    board_output(PIN_MIC_BCLK, 0);
    board_output(PIN_MIC_WS, 0);
}
