/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_I2C_V400_CONFIG_H
#define BKY_I2C_V400_CONFIG_H
#include "i2c-v400-transfer.h"
struct bky_i2c_config {
    uint32_t high[3],low[3],hold,frame;
};
/* Actual clock from the platform clock owner, not the DT requested rate.
 * Modes 0/1/2 are native 100k/400k/1M; zero hold uses the native default 1.
 * This contains no shared CRG clock-tree or pinmux modifications. */
int bky_i2c_config_build(uint32_t actual_clock_hz,unsigned mode,
    uint32_t hold,int restart,struct bky_i2c_config *out);
/* Caller owns the bus, pins, clock and reset lifecycle. Refuses any existing
 * IRQ/DMA/transaction/FIFO owner before the first write. Leaves IRQ masked.
 * No reset/recovery, slave selection or I2C transaction is performed. */
enum bky_i2c_result bky_i2c_config_apply(const struct bky_i2c_io *io,
    const struct bky_i2c_config *config);
#endif
