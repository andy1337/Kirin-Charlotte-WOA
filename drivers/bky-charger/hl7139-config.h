/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HL7139_CONFIG_H
#define BKY_HL7139_CONFIG_H
#include "hl7139-codec.h"
#define BKY_HL7139_MAX_FIELDS 40
struct bky_hl7139_config {
    struct bky_hl7139_field field[BKY_HL7139_MAX_FIELDS];
    uint32_t watchdog_ms;
    uint8_t count,mode,watchdog_disabled;
};
/* Native common initialization then mode optimization; charging remains OFF.
 * IRQ starts masked until its owner explicitly arms it. Does not implement
 * a complete two-chip power-path transition. Output unchanged on failure. */
int bky_hl7139_config_build(const struct bky_hl7139_board *,uint8_t revision,
    enum bky_hl7139_mode,struct bky_hl7139_config *);
uint8_t bky_hl7139_write_mask(uint8_t register_address);
int bky_hl7139_read_allowed(uint8_t register_address);
#endif
