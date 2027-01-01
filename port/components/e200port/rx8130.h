/* The Epson RX8130CE real-time clock at 0x32, on the boards that have one
 * (the Tab5 and the Palmtop). It keeps UTC. Not part of port.h: a board's
 * port_rtc_read and port_rtc_write call these. */
#ifndef RX8130_H
#define RX8130_H

#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

/* Add the clock to this bus; does nothing once it has been added. */
esp_err_t rx8130_attach(i2c_master_bus_handle_t bus);
/* For a board whose clock runs from a primary battery, or a cell that it
 * must not charge: the switch-over to VBAT on (INIEN) and charging off
 * (CHGEN). When the clock lost the time, its other registers are set too,
 * as the datasheet asks: no alarm, timer or interrupt, and FOUT at
 * 32.768 kHz. The time stays lost until rx8130_write. */
esp_err_t rx8130_setup(void);
/* Seconds since 1970 UTC. Reading gives ESP_ERR_INVALID_STATE when the
 * clock says it lost the time. */
esp_err_t rx8130_read(int64_t *unix_s);
esp_err_t rx8130_write(int64_t unix_s);

#endif
