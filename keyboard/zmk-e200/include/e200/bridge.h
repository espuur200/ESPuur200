/*
 * The bench bridge to the ESPuur200 board (src/bridge.c): its console UART,
 * its RESET and its G0.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bytes for the board: queued, and sent by the bridge's thread, after a few
 * 0xF8 wake bytes when the line has been quiet (not in raw mode). Returns
 * how many were taken (fewer when the queue is short of room). Safe in an
 * interrupt. */
size_t e200_bridge_put(const uint8_t *data, size_t n);

/* Room left in that queue. */
size_t e200_bridge_room(void);

/* The command port's bridge turned on or off: with
 * CONFIG_E200_BENCH_BRIDGE_ON_DEMAND the UART from the board receives only
 * while it is on. */
void e200_bridge_listen(bool on);

/* Restart the board: RESET low for 50 ms; with boot, G0 held low across it
 * and 100 ms after, which starts the ROM loader. Sleeps meanwhile. */
void e200_bridge_restart(bool boot);

/* The baud rate both ways: 115200, 230400, 460800 or 921600 (-EINVAL). */
int e200_bridge_baud(uint32_t baud);
uint32_t e200_bridge_get_baud(void);

/* Raw mode: no wake bytes and the transmit pin kept driven (for esptool). */
void e200_bridge_raw(bool on);
bool e200_bridge_is_raw(void);

/* Bytes from and to the board so far, and the receive errors: how many, and
 * the UART_ERROR_* reasons seen, or'ed together. */
void e200_bridge_counts(uint32_t *from_board, uint32_t *to_board, uint32_t *rx_errors,
                        uint32_t *rx_reasons);

/* Defined by the command port (src/bench.c), called by the bridge: what the
 * board sent (in an interrupt), and room made in the queue to the board
 * (from the bridge's thread). */
void e200_bench_from_board(const uint8_t *data, size_t n);
void e200_bench_room_made(void);
