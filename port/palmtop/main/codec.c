/* The NAU88C22 codec: the speaker, the headset's phones and the headset's
 * microphone (audio.c reads that one over I2S; hal_audio.c plays).
 *
 * Written from the datasheet (Nuvoton, rev. 2.2) before there was a board
 * to run it on; docs/dev/hardware/Port-Palmtop.md lists what to check.
 *
 * It is the slave on its own I2S lines, with a master clock of 256 times
 * the rate from the ESP32-S3, so its PLL stays off. The speaker hangs
 * between its two speaker outputs, the right one inverted. The loudness is
 * set at its outputs, after the DAC, so that noise from a fault before them
 * is no louder than the volume allows.
 *
 * The phones are behind 100 uF capacitors. Charging those at each sound
 * would thump in the ears, so the codec's reference stays on from start-up
 * to deep standby, and its tie-off buffer holds idle outputs at it. */
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "palmtop.h"
#include "port.h"

static const char *TAG = "codec";

#define CODEC_ADDR 0x1A

/* Registers, by their numbers in the datasheet. */
enum {
    R_RESET = 0,
    R_POWER1 = 1,
    R_POWER2 = 2,
    R_POWER3 = 3,
    R_FORMAT = 4,
    R_CLOCK1 = 6,
    R_CLOCK2 = 7,
    R_DAC = 10,
    R_ADC = 14,
    R_ADC_L = 15,
    R_SUBMIX = 43,
    R_INPUT = 44,
    R_PGA_L = 45,
    R_BOOST_L = 47,
    R_OUTPUT = 49,
    R_PHONE_L = 52,
    R_PHONE_R = 53,
    R_SPEAKER_L = 54,
    R_SPEAKER_R = 55,
};

/* Power 1: the reference through 80 kOhm and the tie-off buffer; with the
 * amplifiers' bias; and with the headset microphone's supply. */
#define P1_IDLE 0x005
#define P1_ON   0x00D
#define P1_MIC  0x01D
/* Volumes: take effect at once, mute, and 0 dB (1 dB a step, 0 is -57). */
#define VOL_NOW  0x100
#define VOL_MUTE 0x040
#define VOL_0DB  57
/* The phones are this much below the speaker, in dB: a full-scale tone is
 * then about 0.3 V, 3 mW into 32 Ohm. */
#define PHONES_BELOW 10
/* The reference charges 4.7 uF through 80 kOhm: 0.38 s to 63 %. */
#define CHARGE_MS 1500
/* After the outputs come on the codec holds them back for its own time;
 * sound sent sooner than this is lost (6.6). */
#define OUTPUTS_MS 250

static i2c_master_dev_handle_t codec;
static int64_t charged_us; /* when the reference has settled */
static int volume_db = -60;
static bool playing;
static int phones = -1; /* as last seen; -1 before the first look */

typedef struct {
    uint8_t reg;
    uint16_t value;
} setting;

/* A write has 7 bits of register and 9 of data. */
static esp_err_t set(uint8_t reg, uint16_t value)
{
    if (!codec) return ESP_ERR_INVALID_STATE;
    const uint8_t w[2] = {(uint8_t)(reg << 1 | (value >> 8 & 1)), (uint8_t)value};
    esp_err_t err = i2c_master_transmit(codec, w, sizeof w, 100);
    if (err != ESP_OK) ESP_LOGW(TAG, "register %d: %s", reg, esp_err_to_name(err));
    return err;
}

static esp_err_t set_all(const setting *s, size_t n)
{
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < n && err == ESP_OK; i++) err = set(s[i].reg, s[i].value);
    return err;
}
#define SET_ALL(s) set_all(s, sizeof(s) / sizeof(s)[0])

/* ---- Off, and ready ------------------------------------------------------ */

esp_err_t codec_off(void)
{
    /* Any write to register 0 resets the chip, which stays in reset until
     * another register is written (6.2.3): power 1, with all of it off. */
    playing = false;
    esp_err_t err = set(R_RESET, 0);
    return err == ESP_OK ? set(R_POWER1, 0) : err;
}

esp_err_t codec_start(i2c_master_bus_handle_t bus)
{
    if (!codec) {
        const i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                         .device_address = CODEC_ADDR, .scl_speed_hz = 100000};
        ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &codec), TAG, "I2C");
    }
    /* It keeps its state over a reset of this chip, so a crash while
     * something played leaves it on: off first. */
    ESP_RETURN_ON_ERROR(codec_off(), TAG, "off");
    /* No boost at 3.3 V (bits 2 to 4), the thermal cut-out on. */
    ESP_RETURN_ON_ERROR(set(R_OUTPUT, 0x002), TAG, "outputs");
    charged_us = esp_timer_get_time() + CHARGE_MS * 1000;
    return set(R_POWER1, P1_IDLE);
}

/* ---- The headset's plug -------------------------------------------------- */

/* G19 is USB D- too, which reaches test pads only and is a console for
 * bring-up. Making it an input ends that USB until the next start, so it is
 * done at the first sound or recording and not at start-up. */
bool codec_plugged(void)
{
    static bool ready;
    if (!ready) {
        const gpio_config_t cfg = {.pin_bit_mask = 1ull << PIN_PLUG, .mode = GPIO_MODE_INPUT};
        ESP_LOGI(TAG, "G%d senses the headset's plug from here on: no USB on the test pads",
                 PIN_PLUG);
        if (gpio_config(&cfg) != ESP_OK) return false;
        gpio_sleep_sel_dis(PIN_PLUG);
        esp_rom_delay_us(200); /* through 100 kOhm */
        ready = true;
    }
    return gpio_get_level(PIN_PLUG) == 1;
}

/* ---- The clocks, for both ways ------------------------------------------- */

static esp_err_t set_clocks(int rate, uint16_t format)
{
    /* The filters' nearest rate; the real one is the master clock's. */
    uint16_t r = rate >= 40000 ? 0 : rate >= 28000 ? 1 : rate >= 20000 ? 2 : rate >= 14000 ? 3
               : rate >= 10000 ? 4 : 5;
    const setting s[] = {
        {R_CLOCK1, 0x000}, /* from MCLK as it is, and a slave */
        {R_CLOCK2, (uint16_t)(r << 1)},
        {R_FORMAT, format},
    };
    return SET_ALL(s);
}

/* ---- The speaker and the phones ------------------------------------------ */

const port_speaker_pins *port_speaker(void)
{
    static const port_speaker_pins pins = {.mclk = PIN_CODEC_MCLK, .bclk = PIN_CODEC_BCLK,
                                           .ws = PIN_CODEC_FS, .dout = PIN_CODEC_TO};
    return &pins;
}

static uint16_t gain(int db)
{
    int g = VOL_0DB + db;
    return (uint16_t)(VOL_NOW | (g < 0 ? VOL_MUTE : g > VOL_0DB ? VOL_0DB : g));
}

/* One pair sounds, the other is muted, which goes first. Both stay powered
 * while something plays: switched on only then, they would be silent for
 * OUTPUTS_MS. */
static esp_err_t set_volumes(void)
{
    const uint16_t mute = VOL_NOW | VOL_MUTE;
    const uint16_t spk = gain(volume_db), ear = gain(volume_db - PHONES_BELOW);
    const setting to_phones[] = {
        {R_SPEAKER_L, mute}, {R_SPEAKER_R, mute}, {R_PHONE_L, ear}, {R_PHONE_R, ear}};
    const setting to_speaker[] = {
        {R_PHONE_L, mute}, {R_PHONE_R, mute}, {R_SPEAKER_L, spk}, {R_SPEAKER_R, spk}};
    return phones == 1 ? SET_ALL(to_phones) : SET_ALL(to_speaker);
}

bool port_speaker_volume(int db)
{
    volume_db = db;
    if (playing) set_volumes();
    return true;
}

/* The sound follows the plug. The codec could do that by itself, as the
 * plug is on its GPIO1 too (registers 9 and 13), but only 0.3 to 0.45 s
 * after the change, and it cannot say which it has chosen. */
void port_speaker_tick(void)
{
    if (!playing) return; /* silenced meanwhile (port_speaker_quiet) */
    int in = codec_plugged();
    if (in == phones) return;
    phones = in;
    if (set_volumes() != ESP_OK) {
        phones = -1; /* again at the next tick */
        return;
    }
    ESP_LOGI(TAG, "sound to the %s", in ? "headset" : "speaker");
}

esp_err_t port_speaker_on(int rate)
{
    static const setting on[] = {
        {R_SPEAKER_L, VOL_NOW | VOL_MUTE}, {R_SPEAKER_R, VOL_NOW | VOL_MUTE},
        {R_PHONE_L, VOL_NOW | VOL_MUTE},   {R_PHONE_R, VOL_NOW | VOL_MUTE},
        {R_POWER1, P1_ON},
        {R_DAC, 0x008},    /* 128 times oversampling */
        {R_SUBMIX, 0x010}, /* the right speaker output inverted */
        {R_OUTPUT, 0x002},
        {R_POWER3, 0x00F}, /* both DACs and mixers */
        {R_POWER3, 0x06F}, /* and the speaker's outputs */
        {R_POWER2, 0x180}, /* and the phones' */
    };
    int64_t early_us = charged_us - esp_timer_get_time();
    if (early_us > 0) vTaskDelay(pdMS_TO_TICKS(early_us / 1000 + 1));
    ESP_RETURN_ON_ERROR(set_clocks(rate, 0x010 /* I2S, 16 bits */), TAG, "clocks");
    ESP_RETURN_ON_ERROR(SET_ALL(on), TAG, "on");
    vTaskDelay(pdMS_TO_TICKS(OUTPUTS_MS));
    phones = -1;
    playing = true;
    port_speaker_tick();
    return phones < 0 ? ESP_FAIL : ESP_OK;
}

void port_speaker_off(void)
{
    static const setting off[] = {
        {R_SPEAKER_L, VOL_NOW | VOL_MUTE}, {R_SPEAKER_R, VOL_NOW | VOL_MUTE},
        {R_PHONE_L, VOL_NOW | VOL_MUTE},   {R_PHONE_R, VOL_NOW | VOL_MUTE},
        {R_POWER2, 0x000}, {R_POWER3, 0x000}, {R_POWER1, P1_IDLE},
    };
    playing = false;
    if (SET_ALL(off) == ESP_OK) return;
    /* One write lost must not leave it sounding: reset it, and again. */
    for (int i = 0; i < 3; i++)
        if (codec && codec_start(NULL) == ESP_OK) return;
    ESP_LOGE(TAG, "not silenced");
}

/* ---- The headset's microphone -------------------------------------------- */

esp_err_t codec_mic_on(int rate)
{
    static const setting on[] = {
        {R_POWER1, P1_ON},     /* no supply to the microphone yet */
        {R_INPUT, 0x003},      /* the left microphone pair to the left amplifier */
        {R_PGA_L, 0x110},      /* 0 dB */
        {R_BOOST_L, 0x000},    /* and no more, for codec_mic_bias */
        {R_ADC, 0x108},        /* DC removed, 128 times oversampling */
        {R_ADC_L, 0x1FF},      /* digital volume 0 dB */
        {R_POWER2, 0x015},     /* the left amplifier, boost stage and ADC */
    };
    ESP_RETURN_ON_ERROR(set_clocks(rate, 0x070 /* I2S, 32 bits */), TAG, "clocks");
    return SET_ALL(on);
}

esp_err_t codec_mic_bias(void)
{
    return set(R_POWER1, P1_MIC);
}

esp_err_t codec_mic_rest(void)
{
    return set(R_INPUT, 0x000);
}

/* An electret gives about 1 mV for speech at a conversation's distance and
 * 10 mV close to the mouth; full scale is 1 V. So 32 dB: 12 in the input
 * amplifier and the boost stage's 20. To be set by ear on the board. */
esp_err_t codec_mic_listen(void)
{
    static const setting listen[] = {{R_PGA_L, 0x120}, {R_BOOST_L, 0x100}, {R_INPUT, 0x003}};
    return SET_ALL(listen);
}

void codec_mic_off(void)
{
    static const setting off[] = {{R_POWER2, 0x000}, {R_POWER1, P1_IDLE}};
    if (SET_ALL(off) != ESP_OK && codec) codec_start(NULL);
}
