/* The ESPuur200 Keyboard Board, rev A, for the Adafruit nRF52 UF2 bootloader
 * (docs/dev/hardware/Dev-Keyboard-Firmware.md, "The Keyboard Board"). The pins
 * are in keyboard/zmk-e200/boards/e200/e200_keyboard. */
#ifndef E200_KEYBOARD_H
#define E200_KEYBOARD_H

/* The status LED, lit while the pin is high: it breathes while the
 * bootloader waits. */
#define LEDS_NUMBER     1
#define LED_PRIMARY_PIN PINNUM(0, 21)
#define LED_STATE_ON    1

/* The thumbwheel's push, to ground. Held while the board is switched on, it
 * keeps the bootloader running whatever firmware is there: the way back from
 * a firmware that does not start, as the case has no reset button. There is
 * no button for a BLE update. */
#define BUTTON_DFU  PINNUM(0, 24)
#define BUTTON_PULL NRF_GPIO_PIN_PULLUP

/* REG1's inductor is in the module. VDD and VDDH are joined, so REG0 is not
 * used and REGOUT0 stays as it is. */
#define ENABLE_DCDC_1 1

#define BLEDIS_MANUFACTURER "ESPuur200"
#define BLEDIS_MODEL        "Keyboard Board"

/* pid.codes' number for private testing. A device given to others needs one
 * of its own. The bootloader refuses an update of itself over the drive when
 * these differ, so changing them takes SWD or the serial update. */
#define USB_DESC_VID          0x1209
#define USB_DESC_UF2_PID      0x0001
#define USB_DESC_CDC_ONLY_PID 0x0001

/* tools/i2c_keyboard.py looks for this label (OWN_BOOT_LABEL). */
#define UF2_PRODUCT_NAME "ESPuur200 Keyboard Board"
#define UF2_VOLUME_LABEL "E200-BOOT"
#define UF2_BOARD_ID     "nRF52840-ESPuur200-Keyboard-revA"
#define UF2_INDEX_URL    "https://github.com/espuur200/ESPuur200"

#endif
