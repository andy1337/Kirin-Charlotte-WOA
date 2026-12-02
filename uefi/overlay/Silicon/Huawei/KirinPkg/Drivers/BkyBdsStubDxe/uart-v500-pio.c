/* SPDX-License-Identifier: MIT */
#include "uart-v500-pio.h"

/* CONFIG_UART_FIFO_OFFSET_DIFF is disabled in the captured running kernel. */
#define BAUD 0x000u
#define FRAME 0x004u
#define FIFO 0x008u
#define TX 0x00cu
#define RX 0x010u
#define STAT 0x014u
#define MASK 0x01cu
#define RAW 0x020u
#define CONFIG 0x028u
#define ENABLE 0x0007u
#define DMA 0x0060u
#define TX_BUSY 0x001u
#define RX_BUSY 0x002u
#define TX_EMPTY 0x004u
#define TX_FULL 0x008u
#define RX_EMPTY 0x010u
#define RX_ERRORS 0x078u
#define ITERATION_LIMIT 4096u

static int valid_io(const struct bky_uart_io *io)
{
    return io && io->read && io->write;
}

int bky_uart_baud_register(bky_bt_u32 clock_hz, bky_bt_u32 baud,
                           bky_bt_u32 *value, bky_bt_u32 *actual)
{
    unsigned long long q;
    if (value) *value = 0;
    if (actual) *actual = 0;
    if (!value || !actual || !baud || !clock_hz || baud > clock_hz / 16u)
        return BKY_UART_ARGUMENT;
    q = ((unsigned long long)clock_hz * 4u + baud / 2u) / baud;
    if (q < 64u || q > 0x3fffffu) return BKY_UART_ARGUMENT;
    *value = (bky_bt_u32)((q & 63u) << 16) | (bky_bt_u32)(q >> 6);
    *actual = (bky_bt_u32)((unsigned long long)clock_hz * 4u / q);
    return BKY_UART_OK;
}

int bky_uart_configure(const struct bky_uart_io *io, bky_bt_u32 clock_hz,
                       bky_bt_u32 baud)
{
    bky_bt_u32 divisor, actual, control, status;
    if (!valid_io(io) || bky_uart_baud_register(clock_hz, baud, &divisor, &actual))
        return BKY_UART_ARGUMENT;
    control = io->read(io->context, CONFIG);
    status = io->read(io->context, STAT);
    if (control == ~0u || status == ~0u) return BKY_UART_NOT_READY;
    if ((control & DMA) || (status & (TX_BUSY | RX_BUSY)) ||
        (status & (RX_EMPTY | TX_EMPTY)) != (RX_EMPTY | TX_EMPTY))
        return BKY_UART_BUSY;
    if (io->read(io->context, RAW) & RX_ERRORS) return BKY_UART_RECEIVE_ERROR;
    io->write(io->context, MASK, 0x7ffu);  /* 1 masks a UARTv500 interrupt. */
    io->write(io->context, CONFIG, 0xffff0000u); /* hiword write mask */
    io->write(io->context, FRAME, 3u); /* eight bits, no parity, one stop */
    io->write(io->context, FIFO, 0u);  /* RX/TX/RTS one-eighth thresholds */
    io->write(io->context, BAUD, divisor);
    /* Enable UART, TX, RX, CTS, RTS and FIFO. DMA/loopback stay disabled. */
    io->write(io->context, CONFIG, 0x041f041fu);
    control = io->read(io->context, CONFIG);
    return (control & 0xffffu) == 0x041fu ? BKY_UART_OK : BKY_UART_NOT_READY;
}

static int ready(const struct bky_uart_io *io)
{
    bky_bt_u32 config = io->read(io->context, CONFIG);
    return (config & (ENABLE | DMA)) == ENABLE;
}

int bky_uart_transmit(const struct bky_uart_io *io, const bky_bt_u8 *data,
                      bky_bt_u32 length, bky_bt_u32 budget, bky_bt_u32 *done)
{
    if (done) *done = 0;
    if (!valid_io(io) || !done || (!data && length) || budget > ITERATION_LIMIT)
        return BKY_UART_ARGUMENT;
    if (!length || !budget) return BKY_UART_OK;
    if (!ready(io)) return BKY_UART_NOT_READY;
    while (*done < length && *done < budget) {
        bky_bt_u32 status = io->read(io->context, STAT);
        if (status == ~0u) return BKY_UART_NOT_READY;
        if (status & TX_FULL) break;
        io->write(io->context, TX, data[*done]);
        ++*done;
    }
    return BKY_UART_OK;
}

int bky_uart_receive(const struct bky_uart_io *io, bky_bt_u8 *data,
                     bky_bt_u32 capacity, bky_bt_u32 budget, bky_bt_u32 *done)
{
    if (done) *done = 0;
    if (!valid_io(io) || !done || (!data && capacity) || budget > ITERATION_LIMIT)
        return BKY_UART_ARGUMENT;
    if (!capacity || !budget) return BKY_UART_OK;
    if (!ready(io)) return BKY_UART_NOT_READY;
    while (*done < capacity && *done < budget) {
        bky_bt_u32 status = io->read(io->context, STAT), value;
        if (status == ~0u) return BKY_UART_NOT_READY;
        if (io->read(io->context, RAW) & RX_ERRORS) return BKY_UART_RECEIVE_ERROR;
        if (status & RX_EMPTY) break;
        value = io->read(io->context, RX);
        if (value & ~0xffu) return BKY_UART_RECEIVE_ERROR;
        data[*done] = (bky_bt_u8)value;
        ++*done;
    }
    return BKY_UART_OK;
}
