/* The memo button and the recording switch at the lid's edge, as the memo
 * and recording keys, and the clock's alarm line: all of them wake the
 * board.
 *
 * The memo key goes out when the button is pressed and again when it is let
 * go (push to talk, hal.h). The switch sends RecOn and RecOff when it is
 * moved, and RecOn at start-up if it is on already: the board was woken by
 * it, or restarted during a recording. A button held at start-up has woken
 * the board and is a press too; one let go before the start is not.
 *
 * As only a level wakes the chip from light sleep, each pin's interrupt is
 * on the level it is not at; the interrupt masks itself, and the task turns
 * it round once the contact has settled. */
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "e200/hal.h"
#include "palmtop.h"
#include "port.h"

static const char *TAG = "controls";

/* The contact is settled when it reads the same this many times in a row,
 * SETTLE_MS apart. */
#define SETTLE_READS 4
#define SETTLE_MS    5

static TaskHandle_t task;

static void pin_isr(void *arg)
{
    BaseType_t woken = pdFALSE;
    gpio_intr_disable((gpio_num_t)(intptr_t)arg); /* until the task turns it round */
    vTaskNotifyGiveFromISR(task, &woken);
    portYIELD_FROM_ISR(woken);
}

static int settled(int pin)
{
    int level = gpio_get_level(pin);
    for (int same = 1; same < SETTLE_READS;) {
        vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
        int now = gpio_get_level(pin);
        same = now == level ? same + 1 : 1;
        level = now;
    }
    return level;
}

/* Fire, and wake from light sleep, when the pin leaves this level. */
static void arm(int pin, int level)
{
    gpio_wakeup_enable(pin, level ? GPIO_INTR_LOW_LEVEL : GPIO_INTR_HIGH_LEVEL);
    gpio_intr_enable(pin);
}

static void controls_task(void *arg)
{
    (void)arg;
    int memo = 1, rec = 0; /* at rest: let go, off */
    for (;;) {
        int level = settled(PIN_MEMO);
        if (level != memo) port_keys_post_key(E200_KEY_MEMO);
        memo = level;
        level = settled(PIN_REC);
        if (level != rec) port_keys_post_key(level ? E200_KEY_REC_ON : E200_KEY_REC_OFF);
        rec = level;
        arm(PIN_MEMO, memo);
        arm(PIN_REC, rec);
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

esp_err_t controls_start(void)
{
    /* All three have their pull-ups, or are driven both ways, on the
     * board. */
    const gpio_config_t io = {
        .pin_bit_mask = (1ull << PIN_MEMO) | (1ull << PIN_REC) | (1ull << PIN_RTC_IRQ),
        .mode = GPIO_MODE_INPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "pins");
    gpio_sleep_sel_dis(PIN_MEMO);
    gpio_sleep_sel_dis(PIN_REC);
    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err; /* already there is fine */
    if (xTaskCreate(controls_task, "controls", 2560, NULL, 2, &task) != pdPASS)
        return ESP_ERR_NO_MEM;
    const int pins[] = {PIN_MEMO, PIN_REC};
    for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++)
        ESP_RETURN_ON_ERROR(gpio_isr_handler_add(pins[i], pin_isr, (void *)(intptr_t)pins[i]),
                            TAG, "handler");
    return esp_sleep_enable_gpio_wakeup();
}

/* Before deep standby. The memo button is the shared code's wake button
 * (CONFIG_ESP200_WAKE_BUTTON_GPIO). The alarm shares its "any low", unless
 * it is low now, which would wake the board at once. The switch is at rest
 * in either position, so it has EXT0 to itself, set for the other one. */
void port_wake_sources(uint64_t *low_mask)
{
    if (gpio_get_level(PIN_RTC_IRQ))
        *low_mask |= 1ull << PIN_RTC_IRQ;
    else
        ESP_LOGW(TAG, "the clock's alarm line is low: it will not wake the board");
    int level = gpio_get_level(PIN_REC);
    rtc_gpio_pullup_dis(PIN_REC);
    rtc_gpio_pulldown_dis(PIN_REC);
    esp_sleep_enable_ext0_wakeup(PIN_REC, !level);
}
