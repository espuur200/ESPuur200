/*
 * The link to the ESP200's main chip over I2C (src/i2c_link.c).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Queue an 8-byte boot report. 0, 1 when the queue was full and the newest
 * report was replaced by this one, or -EAGAIN when the main chip has not
 * set the report mode (it has not found the keyboard yet). */
int e200_link_queue(const uint8_t report[8]);

/* Pull the interrupt line low for 20 ms whatever the status, which wakes
 * the main chip from deep standby. */
void e200_link_wake(void);

/* One line about the registers and the traffic, for the command port. */
void e200_link_status(char *buf, size_t len);

/* The latest transactions, oldest first: "W10=03" a write of 03 to 0x10,
 * "R70" a read of 0x70, "P" an address-only probe. */
void e200_link_log(char *buf, size_t len);
