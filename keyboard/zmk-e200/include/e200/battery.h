/* The battery's state for the main chip (src/battery.c). */
#pragma once

#include <stdint.h>

#define E200_BATTERY_LEN 4
#define E200_BATTERY_VALID 0x01 /* the gauge answered */
#define E200_BATTERY_USB 0x02   /* USB power is there */

/* The link's register 0x71: percent, flags, millivolts (low byte first).
 * Callable from an interrupt: it copies the last reading. */
void e200_battery_reg(uint8_t out[E200_BATTERY_LEN]);
