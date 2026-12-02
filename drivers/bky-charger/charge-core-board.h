/* SPDX-License-Identifier: GPL-2.0-only */
/* Generated from actual BKY battery DT and native configuration. No granted source power. */
#ifndef BKY_CHARGE_CORE_BOARD_H
#define BKY_CHARGE_CORE_BOARD_H
#include "charge-core-policy.h"
#define BKY_CHARGE_SOH_RATIO 70U
#define BKY_CHARGE_SOH_SCALE 100U
static const struct bky_charge_core_profile BkyChargeCoreBoard={
    .temperature={.band={{-32767,2,-1,0,4100,0},{2,5,-1,1000,4500,0},{5,12,-1,3000,4500,3},{12,43,-1,-1,4500,3},{43,50,-1,3500,4100,3},{50,32767,-1,0,4100,0}},.maximum={2000,3000,4500},.high_temp_limit=1},
    .voltage={{-32767,3400,-1,820,0},{3400,32767,-1,-1,0}},.voltage_count=2,
    .dpm={{-32767,4100,4500,50},{4150,32767,4625,50}},.dpm_count=2,
    .segment={{-32767,4150,10000,4208,50},{4150,4450,7000,4500,0}},.segment_count=2,
    .inductance={{-32767,15,1900,0},{15,32767,1900,0}},.inductance_count=2,
    .dpm_by_voltage=1,.segment_type=2
};
#endif
