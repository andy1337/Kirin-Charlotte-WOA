/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_TELEMETRY_H
#define BKY_HI6526_TELEMETRY_H
#include <stddef.h>
#include <stdint.h>
struct bky_hi6526_identity {uint32_t chip_id;uint16_t revision;};
struct bky_hi6526_state {
    /* Configured current is a register setting, not a measured battery current. */
    uint16_t configured_charge_ma;
    uint8_t buck_ok,charge_done,watchdog_fault,charge_enabled,dpm,thermal;
    uint8_t buck_raw,charge_raw,watchdog_raw;
};
/* Bus callbacks receive the native 16-bit paged register address. They must
 * serialize page select (0x7f) + read under the shared I2C lock. No charger
 * control writes are requested by this telemetry layer. */
struct bky_hi6526_bus {
    void *context;
    int (*acquire)(void *context);
    void (*release)(void *context);
    int (*read)(void *context,uint16_t reg,uint8_t *data,size_t bytes);
};
enum bky_hi6526_result {BKY_HI6526_OK,BKY_HI6526_ARGUMENT,BKY_HI6526_BUSY,
    BKY_HI6526_IO,BKY_HI6526_UNKNOWN_CHIP,BKY_HI6526_UNKNOWN_REVISION};
enum bky_hi6526_result bky_hi6526_identify(const struct bky_hi6526_bus *bus,
    struct bky_hi6526_identity *out);
int bky_hi6526_decode_state(uint16_t revision,uint8_t buck,uint8_t charge,
    uint8_t watchdog,uint8_t enable,uint8_t current,uint8_t dpm,uint8_t thermal,
    struct bky_hi6526_state *out);
enum bky_hi6526_result bky_hi6526_read_state(const struct bky_hi6526_bus *bus,
    const struct bky_hi6526_identity *identity,struct bky_hi6526_state *out);
#endif
