/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_I2C_PLAN_H
#define BKY_HI6526_I2C_PLAN_H
#include <stddef.h>
#include <stdint.h>
/* Native I2C V400 FIFO commands, fixed slave 0x6b. The page select write is
 * required even for telemetry; it must share the bus lock with its read.
 * These are command words, never executable MMIO operations. */
struct bky_hi6526_i2c_plan {
    uint16_t page_select[2];
    uint16_t read[33];
    uint8_t slave,read_commands,receive_bytes;
};
/* Only identity and the audited telemetry registers are accepted.
 * A platform adapter must own clocks, reset, pins, FIFO/IRQ, timeout, and
 * bus serialization before executing any plan. */
int bky_hi6526_i2c_read_plan(uint16_t reg,size_t bytes,
    struct bky_hi6526_i2c_plan *out);
/* Separate narrow ADC access: one-byte control/mode/data reads, or writes
 * to the five ADC controls ONLY. A write uses read[] as its second-phase
 * FIFO command array with receive_bytes=0. No charge-power settings. */
int bky_hi6526_i2c_adc_plan(uint16_t reg,int write,uint8_t value,
    struct bky_hi6526_i2c_plan *out);
/* Separate normal-charge fixed allowlist; no CC/PD, protection-mask, direct
 * charge, BUCK, HIZ, BATFET, reset, efuse, or analog-table writes. */
int bky_hi6526_i2c_charge_plan(uint16_t reg,int write,uint8_t value,
    struct bky_hi6526_i2c_plan *out);
enum bky_hi6526_protocol_engine {BKY_HI6526_ACCP_ENGINE,BKY_HI6526_UFCS_ENGINE,BKY_HI6526_TCPC_ENGINE};
/* Kernel-internal transport only: one fixed engine's register/data windows,
 * <=32 data bytes and no page wrap. Caller owns protocol/USB and shared bus.
 * No protection/efuse/reset/watchdog/charger-enable or arbitrary MMIO API. */
int bky_hi6526_i2c_protocol_plan(enum bky_hi6526_protocol_engine,
    uint16_t reg,int write,const uint8_t *values,size_t bytes,struct bky_hi6526_i2c_plan *out);
#endif
