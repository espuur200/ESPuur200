/*
 * The keyboard's mode, chosen by the slide switch at start-up (src/mode.c):
 * I2C (the link to the ESPuur200's main chip, BLE never started) or Wireless
 * (stock ZMK: USB or BLE).
 */
#pragma once

#include <stdbool.h>

enum e200_mode {
    E200_MODE_I2C = 1,
    E200_MODE_WIRELESS = 2,
};

/* The mode of this run. Without a switch in the device tree, always I2C. */
enum e200_mode e200_mode(void);

/* Whether the mode was set over the command port ("mode i2c|wireless")
 * rather than by the switch, and what the switch said at start-up. */
bool e200_mode_forced(void);
enum e200_mode e200_mode_switch(void);

/* Restart in that mode whatever the switch says (until the switch is moved
 * or the power goes), or with 0 by the switch again. Does not return. */
void e200_mode_force(enum e200_mode mode);

const char *e200_mode_name(enum e200_mode mode);

/* Whether the display board has its supply: false only in Wireless mode on a
 * board whose mode switch node has display-power-gpios. Nothing may drive
 * the lines to the display board (the bridge's TX, its EN and IO0 low is
 * harmless) while it has none, or it is fed through its pins. */
bool e200_display_powered(void);
