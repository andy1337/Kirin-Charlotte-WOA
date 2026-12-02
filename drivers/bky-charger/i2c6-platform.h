/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_I2C6_PLATFORM_H
#define BKY_I2C6_PLATFORM_H
#include <stdint.h>
/* Fixed board banks: 0=I2C6,1=CRG,2=FF810000 mux,3=FF811000 mux/pad.
 * Windows adapter must own assigned ACPI resources and serialize this state
 * with its IRQ and all clients. No shared parent/divider writes. */
struct bky_i2c6_platform_io {
    void *context;
    uint32_t (*read)(void *context,unsigned bank,unsigned offset);
    void (*write)(void *context,unsigned bank,unsigned offset,uint32_t value);
    void (*delay_us)(void *context,unsigned microseconds);
};
struct bky_i2c6_platform_state {
    uint32_t saved[6],current[6],clock_hz;
    unsigned changed,gate_added,attached;
};
enum bky_i2c6_attach_result {
    BKY_I2C6_ATTACHED,BKY_I2C6_ARGUMENT,BKY_I2C6_UNAVAILABLE,
    BKY_I2C6_RESET_ACTIVE,BKY_I2C6_PARENT_GATED,BKY_I2C6_READBACK_FAILED
};
/* Native fixed-rate tree: clk_sys_ini=38.4M/2, or clk_spll/5/div(1..16).
 * Resolve the actual inherited mux/divider; never use DT clock-rate request
 * as proof of the active clock. Registers must come from one coherent D0. */
int bky_i2c6_clock_hz(uint32_t mux_ac,uint32_t divider_e8,uint32_t gate_f8,uint32_t *hz);
/* Native probe reset: only CRG I2C6 bit19, with gate/pins attached and no
 * active transfer, DMA, IRQ owner or queued data. No global/charger reset.
 * Assertion timeout still attempts deassertion. Confirmed deassertion masks
 * and clears this owned controller's reset-default IRQs; caller must stop on
 * failure. This cleanup is also required before gating a failed D0 entry. */
int bky_i2c6_reset_idle(const struct bky_i2c6_platform_io *io,
    const struct bky_i2c6_platform_state *state);
enum bky_i2c6_attach_result bky_i2c6_attach(const struct bky_i2c6_platform_io *io,
    struct bky_i2c6_platform_state *state);
/* After IRQs/transactions stop, restore only our changed pins/added gate.
 * If any pin no longer equals our value, leave that pin untouched. */
void bky_i2c6_detach(const struct bky_i2c6_platform_io *io,struct bky_i2c6_platform_state *state);
#endif
