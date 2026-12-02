// SPDX-License-Identifier: GPL-2.0-only
#include "hi6421v900-spmi.h"
int bky_spmi_gauge_read8(struct bky_spmi_reader *io, uint16_t reg, uint8_t *value)
{
    uint32_t s;
    if (!io || !io->read32 || !io->write32 || !io->delay_us || !value || io->faulted)
        return 0;
    if (!(reg == 0 || reg == 6 || reg == 0x422 ||
          reg == 0x8017 || reg == 0x8018 || reg == 0x8040 ||
          (reg >= 0x41d && reg <= 0x420) ||
          (reg >= 0x4010 && reg <= 0x4021) ||
          (reg >= 0x4037 && reg <= 0x403c))) return 0;
    io->write32(io->context, 0x700, 0x86090000U | reg);
    for (unsigned i = 0; i < 1000; ++i) {
        s = io->read32(io->context, 0x920);
        if (s & 1U) {
            if (s & 4U) return 0;
            *value = (uint8_t)(io->read32(io->context, 0x924) >> 24);
            return 1;
        }
        io->delay_us(io->context, 1);
    }
    io->faulted = 1;
    return 0;
}
