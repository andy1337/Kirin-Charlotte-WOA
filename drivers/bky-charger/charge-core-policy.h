/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_CHARGE_CORE_POLICY_H
#define BKY_CHARGE_CORE_POLICY_H
#include "charge-policy.h"
/* Remaining charging_core.c policy stages. Pure calculation, no activation.
 * Profiles use the selected battery node, not a different board's defaults.
 * Native segment_type=2 means disabled; it is not overridden for fast charge.
 * The caller must supply fresh real NTC, gauge/current, negotiated cable/source,
 * thermal votes and SOH limits. The watchdog/full/recharge controller is separate. */
struct bky_charge_voltage_band {int32_t min_mv,max_mv,input_ma,charge_ma,back_mv;};
struct bky_charge_dpm_band {int32_t min,max,mv,back;};
struct bky_charge_segment_band {int32_t min_mv,max_mv,charge_ma,voltage_mv,back_mv;};
struct bky_charge_inductance_band {int32_t min_soc,max_soc,input_ma,back_soc;};
struct bky_charge_core_profile {
    struct bky_charge_profile temperature;
    struct bky_charge_voltage_band voltage[4];
    struct bky_charge_dpm_band dpm[5];
    struct bky_charge_segment_band segment[3];
    struct bky_charge_inductance_band inductance[4];
    uint8_t voltage_count,dpm_count,segment_count,inductance_count;
    uint8_t dpm_by_voltage,segment_type;
};
struct bky_charge_core_history {
    struct bky_charge_history temperature;
    struct bky_charge_limits voltage_last,segment_last;
    int32_t voltage_mv,dpm_value;
    uint32_t dpm_mv,inductance_ma;
    uint8_t voltage_index,dpm_index,segment_index,inductance_index,segment_flag;
    uint8_t voltage_initialized,dpm_initialized,segment_initialized,inductance_initialized;
};
struct bky_charge_core_reading {
    uint32_t battery_mv,soc,design_fcc_mah,soh_current_ma,soh_voltage_mv;
    int32_t temperature_c,charging_current_ma;
    uint8_t valid,high_power;
};
struct bky_charge_core_decision {
    struct bky_charge_decision charge;
    uint32_t dpm_mv;
    uint8_t segment;
};
int bky_charge_core_profile_valid(const struct bky_charge_core_profile *);
void bky_charge_core_reset(struct bky_charge_core_history *);
int bky_charge_core_step(const struct bky_charge_core_profile *,struct bky_charge_core_history *,
    const struct bky_charge_core_reading *,const struct bky_charge_limits *,struct bky_charge_core_decision *);
#endif
