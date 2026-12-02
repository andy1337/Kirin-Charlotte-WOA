/* SPDX-License-Identifier: MIT
 * BKY SPI-v500 8-bit full-duplex FIFO pump. No OS calls or allocation.
 * Caller owns the bus lock, clocks, pinmux, CS and controller configuration.
 * Precondition: clean, idle RX/TX FIFOs; 8-bit frames; DMA disabled.
 * Only DIN writes and DOUT reads occur here. Nothing resets a peripheral.
 */
#ifndef BKY_SPI_V500_PIO_H
#define BKY_SPI_V500_PIO_H

struct bky_spi_io {
    void *context;
    unsigned int (*read)(void *, unsigned int offset);
    void (*write)(void *, unsigned int offset, unsigned int value);
    unsigned long long (*now_us)(void *);
};
struct bky_spi_progress {
    unsigned int sent, received, status, raw_interrupt;
};
enum bky_spi_result {
    BKY_SPI_OK, BKY_SPI_INVALID, BKY_SPI_NOT_IDLE,
    BKY_SPI_TIMEOUT, BKY_SPI_OVERRUN, BKY_SPI_UNEXPECTED_RX
};

static inline enum bky_spi_result
bky_spi_pio(const struct bky_spi_io *io, const unsigned char *tx,
            unsigned char *rx, unsigned int length, unsigned int timeout_us,
            struct bky_spi_progress *p)
{
    unsigned long long start;
    unsigned int budget, check_due=0;
    if (!io || !io->read || !io->write || !io->now_us || !tx || !rx ||
        !p || !length || length > 65536 || !timeout_us || timeout_us > 100000)
        return BKY_SPI_INVALID;
    p->sent = p->received = 0;
    p->raw_interrupt = io->read(io->context, 0x20);
    p->status = io->read(io->context, 0x1c);
    if (p->raw_interrupt & 1) return BKY_SPI_OVERRUN;
    if ((p->status & (1 | 4 | 16)) != 1) return BKY_SPI_NOT_IDLE;
    start = io->now_us(io->context);
    /* A second bound handles a broken/nonadvancing timer too. */
    budget = length * 256 + 4096;
    while (budget--) {
        /* FIFO availability still has a fresh status read for EVERY byte.
         * Error/time checks can share a bounded sixteen-iteration window;
         * reading all three MMIO/time sources per byte dominated the real
         * board's 5103-byte acquisition. Always recheck before success. */
        if (!check_due) {
            p->raw_interrupt = io->read(io->context, 0x20);
            if (p->raw_interrupt & 1) return BKY_SPI_OVERRUN;
            if (io->now_us(io->context) - start >= timeout_us)
                return BKY_SPI_TIMEOUT;
            check_due=16;
        }
        --check_due;
        p->status = io->read(io->context, 0x1c);
        if (p->status & 4) {
            if (p->received >= p->sent) return BKY_SPI_UNEXPECTED_RX;
            rx[p->received++] = (unsigned char)io->read(io->context, 0x18);
            continue; /* Drain RX before adding more outstanding bytes. */
        }
        if (p->received == length) {
            if ((p->status & (1 | 16)) == 1) {
                p->raw_interrupt=io->read(io->context,0x20);
                if (p->raw_interrupt&1) return BKY_SPI_OVERRUN;
                if (io->now_us(io->context)-start>=timeout_us) return BKY_SPI_TIMEOUT;
                return BKY_SPI_OK;
            }
            continue; /* CS must remain asserted until BSY clears. */
        }
        if (p->sent < length && p->sent - p->received < 256 &&
            (p->status & 2))
            io->write(io->context, 0x14, tx[p->sent++]);
    }
    return BKY_SPI_TIMEOUT;
}
#endif
