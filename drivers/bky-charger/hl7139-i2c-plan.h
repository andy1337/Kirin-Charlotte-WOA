/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HL7139_I2C_PLAN_H
#define BKY_HL7139_I2C_PLAN_H
#include "hi6526-i2c-plan.h"
/* The legacy plan container is shared, but HL7139 has NO page-select phase.
 * Fixed auxiliary slave0x5f. Callers serialize I2C6 with main slave0x6b.
 * Reads exclude read-to-clear events; writes are one-byte masked RMW results
 * from the device owner, never a user-accessible register interface. */
int bky_hl7139_i2c_plan(uint8_t reg,int write,uint8_t value,size_t bytes,
    struct bky_hi6526_i2c_plan *out);
/* Only the dedicated event owner may consume one read-to-clear byte. */
int bky_hl7139_event_plan(uint8_t reg,struct bky_hi6526_i2c_plan *out);
#endif
