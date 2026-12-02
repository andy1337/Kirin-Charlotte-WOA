// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_HI6421V900_SPMI_H
#define BKY_HI6421V900_SPMI_H
#include <stdint.h>
struct bky_spmi_reader {
    void *context;
    uint32_t (*read32)(void *, uint32_t offset);
    void (*write32)(void *, uint32_t offset, uint32_t value);
    void (*delay_us)(void *, unsigned us);
    unsigned faulted;
};
/* Caller serializes entire transactions. Fixed channel2/SID9, read opcode6.
 * The only controller write is command@0x700. No slave writes, data FIFO
 * writes, IRQ acknowledgements, ADC selection, resets or charging controls. */
int bky_spmi_gauge_read8(struct bky_spmi_reader *, uint16_t reg, uint8_t *value);
#endif
