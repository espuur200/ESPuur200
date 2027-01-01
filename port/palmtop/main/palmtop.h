/* The Display Board's pins and its own calls between board.c, audio.c,
 * codec.c, controls.c and storage.c. What the shared port code calls is in port.h;
 * what the display driver, the CrowPanel's, calls is in that board's
 * board.h. */
#ifndef PALMTOP_H
#define PALMTOP_H

#include <stdbool.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

/* The panel (SCK G12, MOSI G11, CS G45, D/C G46, RES G47, BUSY G48) is in
 * the CrowPanel's hal_display.c. */
#define PIN_PANEL_OFF 7  /* the panel's supply: low for on */
#define PIN_SD_OFF    42 /* the card's supply: low for on */
#define PIN_SD_CS     10
#define PIN_SD_MISO   13
#define PIN_SD_SCK    39
#define PIN_SD_MOSI   40
#define PIN_SDA       17 /* the keyboard, the clock, the codec and the front light */
#define PIN_SCL       18
#define PIN_MEMO      1  /* low while pressed */
#define PIN_REC       2  /* the recording switch, high for on, driven both ways */
#define PIN_REC_LED   3  /* high for lit */
#define PIN_RTC_IRQ   8  /* low at an alarm */
#define PIN_MIC_BCLK  4
#define PIN_MIC_WS    5
#define PIN_MIC_DATA  6
#define PIN_CODEC_BCLK 9
#define PIN_CODEC_FS  21
#define PIN_CODEC_TO  38 /* data to the codec */
#define PIN_CODEC_FROM 16
#define PIN_CODEC_MCLK 41
#define PIN_PLUG      19 /* high with a headset in; USB D- too (codec.c) */
/* G15 is the clock's 32.768 kHz (sdkconfig.defaults). */

/* board.c: make the pin an output at this level, kept through light sleep. */
esp_err_t board_output(int pin, int level);

/* audio.c: the microphones' and the codec's clocks low and the recording
 * LED off, at start-up; and the same lines held low through deep standby. */
esp_err_t audio_start(void);
void audio_standby(void);

/* codec.c: the NAU88C22. codec_start silences it and gets it ready, once
 * the bus is up (the bus is only looked at the first time); codec_off
 * powers all of it down. */
esp_err_t codec_start(i2c_master_bus_handle_t bus);
esp_err_t codec_off(void);
bool codec_plugged(void);
/* The headset's microphone, for audio.c, which has the clocks running: on
 * at a low gain without its supply; the supply, whose arrival shows as a
 * step when a microphone is there; its input at rest while that step dies
 * away; and the gain for speech. */
esp_err_t codec_mic_on(int rate);
esp_err_t codec_mic_bias(void);
esp_err_t codec_mic_rest(void);
esp_err_t codec_mic_listen(void);
void codec_mic_off(void);

/* controls.c: watch the memo button and the recording switch. */
esp_err_t controls_start(void);

/* storage.c: the card's supply off and its lines low, held so through deep
 * standby; and the holds let go again at start-up. */
void storage_standby(void);
void storage_release(void);

#endif
