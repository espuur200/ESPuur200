/* Which keyboard sources run. The settings file names them
 * (E200_KEYBOARD_SOURCE): i2c or ble for that one only, any for every
 * source in the build, so that whichever keyboard is there types without
 * changing the file, or none. A source not started takes no heap and no
 * task; the serial console's keys work whatever the choice. Without the
 * setting, the build's default (CONFIG_ESP200_KEYBOARD_DEFAULT_*) is used.
 * A source left out of the build (CONFIG_ESP200_BLE_KEYBOARD,
 * CONFIG_ESP200_I2C_KEYBOARD) cannot be chosen: the setting is then logged
 * and the default started instead.
 *
 * With any, both sources post into the same decoder in hal_keys.c. That
 * suits one keyboard at a time: keys held on two keyboards at once would
 * mix up, and a keyboard going away lets go of every key.
 *
 * The layout (E200_KEYBOARD) is read from the same file and set here. */
#include <string.h>

#include "esp_log.h"
#include "sdkconfig.h"

#include "e200/hal.h"
#include "e200/hidkbd.h"
#include "e200/safefile.h"
#include "e200/settings.h"
#include "port.h"

static const char *TAG = "keyboard";

#if CONFIG_ESP200_KEYBOARD_DEFAULT_ANY
#define DEFAULT_SOURCE "any"
#elif CONFIG_ESP200_KEYBOARD_DEFAULT_I2C
#define DEFAULT_SOURCE "i2c"
#elif CONFIG_ESP200_KEYBOARD_DEFAULT_BLE
#define DEFAULT_SOURCE "ble"
#else
#define DEFAULT_SOURCE "none"
#endif

static bool built(const char *source)
{
    if (strcmp(source, "none") == 0 || strcmp(source, "any") == 0) return true;
#if CONFIG_ESP200_I2C_KEYBOARD
    if (strcmp(source, "i2c") == 0) return true;
#endif
#if CONFIG_ESP200_BLE_KEYBOARD
    if (strcmp(source, "ble") == 0) return true;
#endif
    return false;
}

static bool wanted(const char *source, const char *name)
{
    return strcmp(source, "any") == 0 || strcmp(source, name) == 0;
}

static void started(const char *name, esp_err_t err)
{
    if (err == ESP_OK)
        port_report_memory(name);
    else
        ESP_LOGE(TAG, "the %s keyboard did not start (%s)", name, esp_err_to_name(err));
}

void port_keyboard_start(void)
{
    static e200_settings s; /* too big for the stack; it holds the API key */
    const char *path = e200_hal_settings_file();
    if (path) e200_safe_recover(path);
    e200_settings_read(&s, path);
    e200_hid_layout layout = E200_HID_LAYOUT_US;
    e200_hid_layout_parse(s.keyboard, &layout);
    char source[sizeof s.keyboard_source];
    strcpy(source, s.keyboard_source[0] ? s.keyboard_source : DEFAULT_SOURCE);
    memset(&s, 0, sizeof s);

    if (!built(source)) {
        ESP_LOGW(TAG, "this build has no %s keyboard; using %s", source, DEFAULT_SOURCE);
        strcpy(source, DEFAULT_SOURCE);
    }
    port_keys_set_layout(layout);
    ESP_LOGI(TAG, "source %s, layout %s", source,
             layout == E200_HID_LAYOUT_JIS ? "jis" : "us");

#if CONFIG_ESP200_I2C_KEYBOARD
    if (wanted(source, "i2c")) started("i2c", port_i2c_keyboard_start());
#endif
#if CONFIG_ESP200_BLE_KEYBOARD
    if (wanted(source, "ble")) started("ble", port_ble_keyboard_start());
#endif
}

#if !CONFIG_ESP200_BLE_KEYBOARD
/* No Bluetooth keyboard in this build: Setup leaves its row out. */
bool e200_hal_ble_kbd_state(e200_ble_kbd_state *st)
{
    memset(st, 0, sizeof *st);
    return false;
}

void e200_hal_ble_kbd_forget(void) {}

void e200_hal_ble_kbd_pair(void) {}
#endif
