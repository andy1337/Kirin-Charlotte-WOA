/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_CHARGE_POLICY_H
#define BKY_CHARGE_POLICY_H
#include <stdint.h>

#define BKY_CHARGE_TEMP_BANDS 6
/* Raw -1 current entries are resolved using the native charging_core maximum,
 * then independently capped by the actual negotiated source and thermal limits.
 * All temperatures in this policy are integer Celsius, as in the native core. */
struct bky_charge_band { int32_t min_c,max_c,input_ma,charge_ma,voltage_mv,back_c; };
struct bky_charge_limits { uint32_t input_ma,charge_ma,voltage_mv; };
struct bky_charge_profile {
    struct bky_charge_band band[BKY_CHARGE_TEMP_BANDS];
    struct bky_charge_limits maximum;
    uint8_t high_temp_limit;
};
struct bky_charge_decision {
    struct bky_charge_limits limit;
    uint8_t enabled,warm,overheated,band;
};
struct bky_charge_history {
    struct bky_charge_limits previous;
    int32_t previous_c;
    uint8_t initialized,previous_band,warm,overheat_count;
};
/* No I/O or register writes. Caller must have fresh NTC, pack voltage and source
 * negotiation. A missing/invalid reading disables charging and resets hysteresis;
 * it never substitutes an assumed room temperature. Zero ceilings disable charge.
 * This temperature stage does NOT implement the remaining native voltage/SOC,
 * input DPM, adapter negotiation, thermal votes, termination or watchdog stages. */
int bky_charge_profile_valid(const struct bky_charge_profile *profile);
void bky_charge_policy_reset(struct bky_charge_history *history);
int bky_charge_policy_step(const struct bky_charge_profile *profile,
    struct bky_charge_history *history,int readings_valid,int32_t temperature_c,
    uint32_t battery_mv,const struct bky_charge_limits *ceilings,
    struct bky_charge_decision *out);
#endif
