/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual BKY auxiliary chip DT, not an activation request. */
#ifndef BKY_HL7139_BOARD_H
#define BKY_HL7139_BOARD_H
#include "hl7139-codec.h"
static const struct bky_hl7139_board BkyHl7139Board={
    .slave=95U,
    .frequency_khz=500U,
    .watchdog_ms=1000U,
    .sense_actual=10U,
    .sense_config=50U,
    .sc_input_ocp_ma=3750U,
    .sc_battery_ocp_ma=7000U,
    .battery_ovp_mv=4600U,
    .poll_irq=0U,
    .role=1U,
};
#endif
