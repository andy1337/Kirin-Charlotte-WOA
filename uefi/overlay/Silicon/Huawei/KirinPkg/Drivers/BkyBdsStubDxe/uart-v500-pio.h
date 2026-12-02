/* SPDX-License-Identifier: MIT
 * UARTv500 PIO transport, derived from the published Huawei register layout.
 * Caller owns power, clock, reset, pinmux, firmware and controller lifetime.
 * This is NOT a PL011 UART. All functions require serialized, live MMIO.
 */
#ifndef BKY_UART_V500_PIO_H
#define BKY_UART_V500_PIO_H
#include "bfgx-codec.h"

struct bky_uart_io {
    void *context;
    bky_bt_u32 (*read)(void *context, bky_bt_u32 offset);
    void (*write)(void *context, bky_bt_u32 offset, bky_bt_u32 value);
};

enum bky_uart_result {
    BKY_UART_OK = 0,
    BKY_UART_ARGUMENT = -1,
    BKY_UART_BUSY = -2,
    BKY_UART_NOT_READY = -3,
    BKY_UART_RECEIVE_ERROR = -4
};

/* Pure arithmetic: 16x oversampling, fractional divisor, no MMIO. Actual
 * clock comes from the board clock tree, not its nominal DT clock-rate.
 */
int bky_uart_baud_register(bky_bt_u32 clock_hz, bky_bt_u32 baud,
                           bky_bt_u32 *value, bky_bt_u32 *actual_baud);

/* Configure an idle, exclusively owned controller for 8N1 RTS/CTS PIO.
 * Refuses active DMA, unread RX, busy TX/RX, and a nonempty transmit FIFO.
 * Never turns off another owner's DMA or flushes incoming data.
 * Caller must restore/reinitialize its own controller on device teardown.
 */
int bky_uart_configure(const struct bky_uart_io *io, bky_bt_u32 clock_hz,
                       bky_bt_u32 baud);

/* Bounded nonblocking pumps. 'done' is meaningful even with partial I/O.
 * No spin loop, timeout, allocation, interrupt clearing or implicit flush.
 * Repeated calls are scheduled by the driver; RX errors stop before a FIFO
 * read and must be handled by the owning driver's recovery state machine.
 */
int bky_uart_transmit(const struct bky_uart_io *io, const bky_bt_u8 *data,
                      bky_bt_u32 length, bky_bt_u32 budget, bky_bt_u32 *done);
int bky_uart_receive(const struct bky_uart_io *io, bky_bt_u8 *data,
                     bky_bt_u32 capacity, bky_bt_u32 budget, bky_bt_u32 *done);
#endif
