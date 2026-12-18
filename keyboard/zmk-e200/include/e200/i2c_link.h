/*
 * The link to the ESPuur200's main chip over I2C (src/i2c_link.c).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Queue an 8-byte boot report. 0, 1 when the queue was full and the newest
 * report was replaced by this one, or -EAGAIN when the main chip has not
 * set the report mode (it has not found the keyboard yet). */
int e200_link_queue(const uint8_t report[8]);

/* Whether ZMK's keyboard reports go to the link (true) or to USB or BLE.
 * It starts on in the I2C mode and off in the Wireless one, where turning
 * it on is refused (-EPERM: the link does not answer then). Setting it
 * lets every key go on both sides. Call it from the system work queue,
 * where ZMK makes its reports. */
bool e200_link_output(void);
int e200_link_set_output(bool on);

/* The mode register: 3 once the main chip has found the keyboard. */
uint8_t e200_link_mode(void);

/* Stop answering on I2C for ms milliseconds (the line let go, the queue
 * emptied), then come back in mode 0 and call back(), as a keyboard
 * unplugged and plugged in again. -EPERM in the Wireless mode. */
int e200_link_gone(uint32_t ms, void (*back)(void));

/* Called by the link when the main chip changes the mode register (in its
 * interrupt), and on coming back; the command port defines it. */
void e200_link_mode_changed(uint8_t mode);

/* Pull the interrupt line low for 20 ms whatever the status, which wakes
 * the main chip from deep standby. Done once at each start in the I2C
 * mode. */
void e200_link_wake(void);

/* Whether the main chip is reading the keyboard: the report mode set and a
 * read within the last 2.5 s (it reads at least every second while it
 * runs, and not at all in deep standby). */
bool e200_link_listening(void);

/* Reports waiting for the main chip (0 outside the report mode). */
uint8_t e200_link_queued(void);

/* Before the keyboard turns itself off: the queue emptied, the line let go
 * and kept so, as the nRF keeps its pins as they are in System OFF. */
void e200_link_off(void);

/* One line about the registers and the traffic, for the command port:
 * reports counts those queued, unread those made before the main chip set
 * the report mode, last the latest report read from 0x70. */
void e200_link_status(char *buf, size_t len);

/* The latest transactions, oldest first: "W10=03" a write of 03 to 0x10,
 * "R70" a read of 0x70 with no report waiting, "R70:02.4f" one that took
 * a report off the queue (its modifiers and first key), "P" an
 * address-only probe. */
void e200_link_log(char *buf, size_t len);

/* How long the latest reports (up to 128) waited in the queue until the
 * main chip asked for them at 0x70, in microseconds: "n=N min=.. median=..
 * p90=.. max=.. us". Starts the count again. */
void e200_link_waits(char *buf, size_t len);
