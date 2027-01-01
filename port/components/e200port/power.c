/* Power (step 13j; docs/dev/hardware/Dev-Port-Layer.md, "Power states"):
 *
 *   writing       the CPU at 240 MHz from each key until the app waits for
 *                 the next one; while it waits, 80 MHz and automatic light
 *                 sleep (frequency scaling, CONFIG_PM_ENABLE)
 *   short idle    IDLE_MS without a key (E200_SCREEN_OFF): backlight off and the panel
 *                 asleep (at the next key wait, so that the run loop has
 *                 drawn the status row's sleep icon first: an e-paper
 *                 panel keeps it), waits stretched to IDLE_WAIT_MS; Wi-Fi dropped
 *                 after WIFI_OFF_MS, unless an SSH session is open
 *                 (port_power_net_hold). Any key brings the screen back
 *                 and is kept
 *   deep standby  STANDBY_MS without a key (E200_STANDBY), or at once by
 *                 the standby key (E200_KEY_STANDBY, the keyboards' ON
 *                 key): the session written (the run loop's
 *                 e200_app_checkpoint), the board's supplies off
 *                 (port_rails_off) and deep sleep until the I2C keyboard's
 *                 interrupt line or the wake button
 *                 (CONFIG_ESP200_WAKE_BUTTON_GPIO) goes low (EXT1); the
 *                 next start is a full one
 *   power key     a short press: the session written, then the board off
 *                 (port_pmic_off); the power key starts it again. A board
 *                 that cannot switch itself off goes to deep standby
 *                 instead
 *
 * On the CoreS3-SE the supplies are the AXP2101's LDOs and the wake line
 * is G8. The power key reaches only the AXP2101's PWRON, and its IRQ pin no
 * GPIO (M5Unified's notes on the CoreS3 say the same), so the key cannot
 * wake the chip from deep sleep: it is read over I2C every KEY_POLL_MS
 * while the board runs, and a press turns the PMIC off instead, which the
 * key itself undoes. From deep standby, the reset button or the I2C
 * keyboard starts the board.
 *
 * Light sleep never happens while a USB host is connected, because the USB
 * Serial/JTAG console does not work across it: a lock holds the chip awake
 * until the host has looked absent (no frames, usb_serial_jtag_is_connected)
 * at every key wait for USB_GRACE_MS. ESP-IDF's own option for this,
 * CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION, lets go after 3 ms without a frame,
 * which a flash erase or the radios cause while the host is still there.
 * The idle states and deep standby work either way. With the console on
 * the bench UART (hal_keys.c), each byte that comes on it holds light sleep
 * off for two seconds instead. A board whose console is a UART behind a USB
 * bridge chip (the CrowPanel's CH340) cannot tell whether a host is there;
 * CONFIG_ESP200_CONSOLE_KEEPS_AWAKE takes one to be there always, so that
 * the first bytes of a key are not lost waking the chip. */
#include <stdatomic.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "soc/soc_caps.h"

#include "e200/font.h"
#include "e200/hal.h"
#include "port.h"

static const char *TAG = "power";

/* The defaults; the settings' E200_SCREEN_OFF and E200_STANDBY replace
 * them (e200_hal_power_timeouts), 0 there being never. */
#define IDLE_MS       (60 * 1000)
#define WIFI_OFF_MS   (5 * 60 * 1000)
#define STANDBY_MS    (15 * 60 * 1000)
#define NEVER         UINT64_MAX
#define KEY_POLL_MS   250
/* In short idle a wait the app gives of at least this long is stretched to
 * IDLE_WAIT_MS, so the chip wakes once a second rather than four times. */
#define STRETCH_FROM_MS 250
#define IDLE_WAIT_MS  1000
/* After a session write failed, the next try at standby. */
#define RETRY_MS      60000
/* How long the USB host must look absent before light sleep is let in,
 * and at start-up, where the host takes about 2.5 s to have the board
 * enumerated again after deep standby. */
#define USB_GRACE_MS  2000
#define USB_START_GRACE_MS 5000

#if CONFIG_ESP200_I2C_KEYBOARD && CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO >= 0
#define WAKE_GPIO CONFIG_ESP200_I2C_KEYBOARD_INT_GPIO
#else
#define WAKE_GPIO -1
#endif
#define WAKE_BUTTON CONFIG_ESP200_WAKE_BUTTON_GPIO
/* Deep sleep wakes only on an RTC pin (the ESP32-P4's are G0-G15; the Tab5
 * Keyboard's interrupt is G50). Without one the board could only be started
 * again by the reset button, so it never goes to deep standby on a timer
 * (the settings' E200_STANDBY too) and the screen-off idle is all it has. */
#if WAKE_GPIO >= 0 && WAKE_GPIO < SOC_RTCIO_PIN_COUNT
#define WAKE_LINE 1
#else
#define WAKE_LINE 0
#endif
#if WAKE_BUTTON >= 0 && WAKE_BUTTON < SOC_RTCIO_PIN_COUNT
#define WAKE_KEY 1
#else
#define WAKE_KEY 0
#endif
#define DEEP_STANDBY (WAKE_LINE || WAKE_KEY)

enum { DOWN_NONE, DOWN_STANDBY, DOWN_OFF };

#if CONFIG_PM_ENABLE
static esp_pm_lock_handle_t cpu_lock, usb_lock;
static bool usb_held;
static uint64_t usb_seen_ms;
#endif
static bool busy;
static uint64_t last_key_ms;
static uint64_t next_key_poll;
static uint64_t down_retry_at;
static _Atomic bool idle; /* also read by the BLE keyboard's task */
static bool panel_asleep; /* port_display_sleep(true) sent for short idle */
static bool wifi_off;
static int down;
static _Atomic int net_holds; /* open SSH sessions (port_power_net_hold) */
static _Atomic int transfers; /* sessions moving files (port_power_transfer) */

static uint64_t ready_ms; /* when the editor first waited for a key */
static uint64_t idle_ms = IDLE_MS, standby_ms = DEEP_STANDBY ? STANDBY_MS : NEVER;

void e200_hal_power_timeouts(int screen_off_s, int standby_min)
{
    idle_ms = screen_off_s > 0 ? (uint64_t)screen_off_s * 1000u : NEVER;
    standby_ms = standby_min > 0 && DEEP_STANDBY ? (uint64_t)standby_min * 60000u : NEVER;
    ESP_LOGI(TAG, "screen off after %d s, standby after %d min (0: never)", screen_off_s,
             standby_min);
}

static const char *wake_cause(void)
{
    static char other[24];
    uint32_t causes = esp_sleep_get_wakeup_causes();
#if WAKE_KEY
    if ((causes & (1u << ESP_SLEEP_WAKEUP_EXT1)) &&
        (esp_sleep_get_ext1_wakeup_status() & (1ULL << WAKE_BUTTON)))
        return "wake button";
#endif
#if SOC_PM_SUPPORT_EXT0_WAKEUP
    /* Only a board's port_wake_sources arms it. */
    if (causes & (1u << ESP_SLEEP_WAKEUP_EXT0)) return "board's switch";
#endif
#if WAKE_LINE
    if ((causes & (1u << ESP_SLEEP_WAKEUP_EXT1)) &&
        !(esp_sleep_get_ext1_wakeup_status() & (1ULL << WAKE_GPIO)))
        return "another of the board's lines";
#endif
    if (causes & (1u << ESP_SLEEP_WAKEUP_EXT1)) return "keyboard line";
    if (causes & ~(1u << ESP_SLEEP_WAKEUP_UNDEFINED)) {
        snprintf(other, sizeof other, "0x%lx", (unsigned long)causes);
        return other;
    }
    return "none";
}

esp_err_t port_power_init(void)
{
    port_power_key_pressed(); /* a press from before the start is not for us */
    last_key_ms = e200_hal_millis();
#if CONFIG_PM_ENABLE
    const esp_pm_config_t cfg = {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
#if CONFIG_IDF_TARGET_ESP32P4
        .min_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, /* no frequency scaling on the P4 */
#else
        .min_freq_mhz = 80,
#endif
        .light_sleep_enable = true,
    };
    esp_err_t err = esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "busy", &cpu_lock);
    if (err == ESP_OK) err = esp_pm_lock_acquire(cpu_lock);
    if (err == ESP_OK) busy = true;
    /* A host is taken to be there at first, as ESP-IDF does. */
    if (err == ESP_OK) err = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "usb host", &usb_lock);
    if (err == ESP_OK) err = esp_pm_lock_acquire(usb_lock);
    if (err == ESP_OK) {
        usb_held = true;
        usb_seen_ms = e200_hal_millis() + USB_START_GRACE_MS - USB_GRACE_MS;
    }
    if (err == ESP_OK) err = esp_pm_configure(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "frequency scaling: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "CPU %d-%d MHz, light sleep between keys", cfg.min_freq_mhz,
             cfg.max_freq_mhz);
#else
    ESP_LOGI(TAG, "no frequency scaling (CONFIG_PM_ENABLE is off)");
#endif
    return ESP_OK;
}

void port_power_busy(bool on)
{
#if CONFIG_PM_ENABLE
    if (!cpu_lock || on == busy) return;
    if (on)
        esp_pm_lock_acquire(cpu_lock);
    else
        esp_pm_lock_release(cpu_lock);
    busy = on;
#else
    (void)on;
#endif
}

static void enter_idle(void);

static void wake(void)
{
    if (idle) {
        if (panel_asleep) port_display_sleep(false);
        panel_asleep = false;
        idle = false;
        ESP_LOGI(TAG, "short idle over");
    }
    if (wifi_off) {
        port_net_pause(false);
        wifi_off = false;
    }
}

void port_power_key(void)
{
    last_key_ms = e200_hal_millis();
    wake();
}

void port_power_screen_off(void)
{
    last_key_ms = e200_hal_millis();
    enter_idle();
}

/* As the power key, an asked-for standby does not wait for files that are
 * moving; a failed session write keeps the board on, as for the timer. */
void port_power_standby(void)
{
    last_key_ms = e200_hal_millis();
    if (!DEEP_STANDBY) {
        ESP_LOGI(TAG, "standby key: no deep standby on this board, the screen off");
        enter_idle();
        return;
    }
    ESP_LOGI(TAG, "standby key");
    if (down == DOWN_NONE) down = DOWN_STANDBY;
}

bool port_power_idle(void)
{
    return idle;
}

bool e200_hal_power_idle(void)
{
    return idle;
}

/* The panel goes to sleep at the next poll, after the run loop has drawn
 * the screen with the sleep icon. */
static void enter_idle(void)
{
    if (idle) return;
    idle = true;
    ESP_LOGI(TAG, "short idle");
}

static void watch_usb(uint64_t now)
{
#if CONFIG_PM_ENABLE
    if (!usb_lock) return;
#if CONFIG_ESP200_CONSOLE_KEEPS_AWAKE
    usb_seen_ms = now;
#else
    if (usb_serial_jtag_is_connected()) usb_seen_ms = now;
#endif
    bool want = now < usb_seen_ms || now - usb_seen_ms < USB_GRACE_MS; /* seen_ms may be ahead at start */
    if (want == usb_held) return;
    if (want)
        esp_pm_lock_acquire(usb_lock);
    else
        esp_pm_lock_release(usb_lock);
    usb_held = want;
    ESP_LOGI(TAG, "%s", want ? "USB host back: no light sleep" : "no USB host: light sleep allowed");
#else
    (void)now;
#endif
}

int port_power_poll(int wait_ms)
{
    uint64_t now = e200_hal_millis();
    if (!ready_ms) {
        ready_ms = now;
        ESP_LOGI(TAG, "editor ready at %llu ms; woken by: %s", (unsigned long long)now,
                 wake_cause());
    }
    watch_usb(now);
    if (now >= next_key_poll) {
        next_key_poll = now + KEY_POLL_MS;
        if (port_power_key_pressed() && down == DOWN_NONE) {
            ESP_LOGI(TAG, "power key");
            down = DOWN_OFF;
        }
    }
    if (idle && !panel_asleep) {
        port_display_sleep(true);
        panel_asleep = true;
    }
    uint64_t quiet = now - last_key_ms;
    if (quiet >= idle_ms) enter_idle();
    if (idle && !wifi_off && quiet >= WIFI_OFF_MS && atomic_load(&net_holds) == 0) {
        port_net_pause(true);
        wifi_off = true;
    }
    if (down == DOWN_NONE && quiet >= standby_ms && now >= down_retry_at &&
        atomic_load(&transfers) == 0)
        down = DOWN_STANDBY;
    if (idle && wait_ms >= STRETCH_FROM_MS && wait_ms < IDLE_WAIT_MS) wait_ms = IDLE_WAIT_MS;
    return wait_ms;
}

void port_power_net_hold(bool hold)
{
    atomic_fetch_add(&net_holds, hold ? 1 : -1);
}

void port_power_transfer(bool on)
{
#if CONFIG_PM_ENABLE
    static esp_pm_lock_handle_t lock;
    static _Atomic bool made;
    if (!atomic_load(&made)) {
        /* The first call comes from an SSH worker; two at once are not
         * expected, but a second lock would only be a spare. */
        if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "transfer", &lock) == ESP_OK)
            atomic_store(&made, true);
    }
    if (atomic_load(&made)) {
        if (on)
            esp_pm_lock_acquire(lock);
        else
            esp_pm_lock_release(lock);
    }
#endif
    int was = atomic_fetch_add(&transfers, on ? 1 : -1);
    ESP_LOGI(TAG, "%s", on ? (was == 0 ? "files moving: full speed, no standby" : "files moving")
                           : (was == 1 ? "files stopped" : "files moving elsewhere"));
}

/* The microphone check ('r'): 4 s at 16 kHz, logging the peak and the RMS of
 * every half second (speak, or tap near it, while it runs). */
static void mic_check(void)
{
    esp_err_t err = port_mic_start(16000);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "microphone: %s", esp_err_to_name(err));
        return;
    }
    static int16_t buf[320];
    for (int half = 0; half < 8; half++) {
        int64_t sum = 0;
        int peak = 0, n = 0;
        /* The part of it at 1 kHz (Goertzel, 16 samples a turn): another
         * board's port_speaker_test, told from the room's noise. */
        const float two_cos = 1.847759f; /* 2 cos(2 pi / 16) */
        float s1 = 0, s2 = 0;
        while (n < 8000) {
            int got = port_mic_read(buf, 320, 100);
            if (got < 0) break;
            for (int i = 0; i < got; i++) {
                int v = buf[i] < 0 ? -buf[i] : buf[i];
                if (v > peak) peak = v;
                sum += (int64_t)buf[i] * buf[i];
                float s0 = (float)buf[i] + two_cos * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            n += got;
        }
        float tone = s1 * s1 + s2 * s2 - two_cos * s1 * s2; /* (n A / 2) squared */
        printf("[e200-mic %d.%d s: %d samples, peak %d, rms %d, 1 kHz %d]\n", half / 2,
               (half % 2) * 5, n, peak, n ? (int)__builtin_sqrt((double)sum / n) : 0,
               n ? (int)(__builtin_sqrt(tone < 0 ? 0 : tone) * 1.41421 / n) : 0);
        if (n == 0) break;
    }
    port_mic_stop();
}

void __attribute__((weak)) port_power_survey(bool start)
{
    (void)start;
    ESP_LOGW(TAG, "no power survey on this board");
}

void port_power_command(int c)
{
    switch (c) {
    case 'i':
        /* As if the last key had come IDLE_MS ago. */
        last_key_ms = e200_hal_millis() - IDLE_MS;
        enter_idle();
        break;
    case 's':
        if (!DEEP_STANDBY) {
            ESP_LOGW(TAG, "no RTC pin for the keyboard line: no deep standby here");
            break;
        }
        down = DOWN_STANDBY;
        break;
    case 'b':
        down = DOWN_OFF;
        break;
    case 'q':
    case 'Q':
        port_power_survey(c == 'q');
        break;
    case 'w':
        /* The start, for tools/device_power.py: after deep standby it is
         * over before the host has the console open again. */
        printf("[e200-power wake=%s ready=%llu]\n", wake_cause(), (unsigned long long)ready_ms);
        break;
    case 'l':
        /* Which locks keep the chip awake (and, with CONFIG_PM_PROFILING,
         * the time spent in each mode). */
#if CONFIG_PM_ENABLE
        esp_pm_dump_locks(stdout);
#endif
        break;
    case 'n':
    case 'N':
        /* Wi-Fi off ('n') or on again ('N'), as a drop and a return of
         * the network: for the combined-load checks. A key does not undo
         * 'n'; the idle timer's own Wi-Fi off is kept apart. */
        port_net_pause(c == 'n');
        break;
    case 'm':
        /* Memory now; the heap minimum is since the start. The stack
         * margin is the console reader's, not the editor's. */
        port_report_memory("bench");
        break;
    case 'r':
        mic_check();
        break;
    case 't':
        /* The speaker: 3 s of 1 kHz at the volume set, for another board's
         * microphone ('r') or an ear. */
        port_speaker_test(3000);
        break;
    case 'g':
        /* The 16-dot font the other way, smoothed or bitmap, until the
         * next start, without Setup writing the settings: for measuring
         * the smoothed fonts (step E11d). Seen at the next key. */
        e200_font_set_smooth16(!e200_font_smooth16());
        ESP_LOGI(TAG, "16-dot font: %s until restart",
                 e200_font_smooth16() ? "smoothed" : "bitmap");
        break;
    case 'B':
        /* Bold before Regular where the fonts file has both, until the
         * next start: for choosing the weight (step E11e). Seen at the
         * next key. */
        e200_font_set_bold_first(!e200_font_bold_first());
        ESP_LOGI(TAG, "smoothed fonts: %s first until restart",
                 e200_font_bold_first() ? "Bold" : "Regular");
        break;
    case 'f':
#if CONFIG_ESP200_BLE_KEYBOARD
        port_ble_keyboard_forget();
#endif
        break;
    default:
        ESP_LOGW(TAG, "unknown power command 0x%02x", c & 0xFF);
        break;
    }
}

bool e200_hal_power_down_due(void)
{
    return down != DOWN_NONE;
}

__attribute__((weak)) void port_wake_sources(uint64_t *low_mask)
{
    (void)low_mask;
}

static void deep_sleep(void)
{
    /* Nothing armed for light sleep (a timer among them) carries over. */
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
#if CONFIG_ESP_CONSOLE_UART && CONFIG_ESP_CONSOLE_UART_TX_GPIO >= 0
    /* The bench UART's TX floats in deep sleep, and the XIAO's input on it
     * has no pull of its own: hold it high (it idles high), or the XIAO
     * reads noise. The hold lasts into the next start, until hal_keys.c
     * lets go, so the start's first lines are not sent on it. */
    gpio_hold_en(CONFIG_ESP_CONSOLE_UART_TX_GPIO);
#endif
#if DEEP_STANDBY
    /* The lines idle high on the keyboard's or the button's pull-up or,
     * without one, on the chip's own, which needs the RTC peripherals
     * powered. Either going low wakes the board. */
    uint64_t mask = 0;
#if WAKE_LINE
    mask |= 1ULL << WAKE_GPIO;
    rtc_gpio_pullup_en(WAKE_GPIO);
    rtc_gpio_pulldown_dis(WAKE_GPIO);
#endif
#if WAKE_KEY
    mask |= 1ULL << WAKE_BUTTON;
    rtc_gpio_pullup_en(WAKE_BUTTON);
    rtc_gpio_pulldown_dis(WAKE_BUTTON);
#endif
    port_wake_sources(&mask);
    esp_sleep_enable_ext1_wakeup_io(mask, ESP_EXT1_WAKEUP_ANY_LOW);
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
#else
    ESP_LOGW(TAG, "no keyboard line in this build: only the reset button wakes the board");
#endif
    port_speaker_quiet();
    port_rails_off();
    esp_deep_sleep_start();
}

void e200_hal_power_down(bool saved)
{
    int why = down;
    down = DOWN_NONE;
    if (why == DOWN_NONE) return;
    if (!saved) {
        /* Never lose unsaved text to standby: stay on and try again later.
         * After the power key, show the message the app left. */
        ESP_LOGW(TAG, "the session was not written; staying on");
        down_retry_at = e200_hal_millis() + RETRY_MS;
        if (why == DOWN_OFF) port_power_key();
        return;
    }
    ESP_LOGI(TAG, "%s", why == DOWN_OFF ? "off until the power key" : "deep standby");
    port_display_sleep(true);
    port_net_pause(true);
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(50)); /* the log lines out */
    if (why == DOWN_OFF) {
        port_rails_off();
        port_pmic_off();
        /* The chip loses power within milliseconds. If it is still here,
         * the board stayed on (on the CoreS3-SE, the AXP2101), or it
         * cannot switch itself off: deep standby instead. */
        vTaskDelay(pdMS_TO_TICKS(1000));
        ESP_LOGW(TAG, "the board stayed on; deep standby instead");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    deep_sleep();
}
