/* Tab5 board start-up: the two PI4IOE5V6408 expanders on the main I2C bus
 * (G31 SDA, G32 SCL) and the rails behind them. Pin and bit meanings are in
 * docs/dev/hardware/Port-Tab5.md. */
#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

/* Expander 1 (0x43) bits */
#define TAB5_X1_RF_ANT   0   /* antenna select: low internal, high external */
#define TAB5_X1_SPK_EN   1
#define TAB5_X1_EXT5V    2   /* Port A and M-Bus 5 V */
#define TAB5_X1_LCD_EN   4   /* display: input with pull-up = on, output low = off */
#define TAB5_X1_TOUCH_EN 5
#define TAB5_X1_CAM_EN   6
#define TAB5_X1_HP_DET   7   /* input: high with headphones plugged in */
/* Expander 2 (0x44) bits */
#define TAB5_X2_WLAN_PWR 0   /* ESP32-C6 supply */
#define TAB5_X2_USB5V    3   /* USB-A host power */

/* The panel variants of the Tab5 (docs/dev/hardware/Port-Tab5.md). */
typedef enum { TAB5_PANEL_UNKNOWN, TAB5_PANEL_ILI9881C, TAB5_PANEL_ST7123, TAB5_PANEL_ST7121 } tab5_panel;
/* Which one this unit has, from the touch controller (the sticker can be wrong):
 * firmware byte 3 at 0x55 is ST7123, 1 is ST7121, a GT911 at 0x14 is ILI9881C. */
tab5_panel tab5_panel_variant(void);

/* The I2C bus, made on first use. */
esp_err_t tab5_i2c(i2c_master_bus_handle_t *bus);
/* Set a bit of an expander's output (the pin becomes an output), or release
 * a pin as an input with its pull-up (`release`). */
esp_err_t tab5_x_set(int expander, int bit, bool level);
esp_err_t tab5_x_release(int expander, int bit);
/* Start-up: the bus and the rails the display needs (LCD and touch). */
esp_err_t tab5_board_init(void);

/* touch.c: the touch panel as keys (taps on the function-key row and the
 * title row, swipes as paging); started once the display is up. */
esp_err_t tab5_touch_start(void);
/* hal_display.c: the picture's rotation now, 0 or 180 degrees, which
 * touch.c follows. */
int tab5_display_rotation(void);

/* survey.c: the power survey (a wake from its deep sleep is handled first thing). */
void tab5_survey_early(void);
