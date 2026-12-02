// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_BATTERY_NATIVE_CURRENT_AVERAGE_H
#define BKY_BATTERY_NATIVE_CURRENT_AVERAGE_H
#include <stdint.h>

/* Source-compatible Coulomb current average: one sample per normal 20s SOC
 * work pass, ten-entry ring, published only after more than six samples.
 * Positive output means charging, matching the native charger caller. */
struct bky_battery_native_current_average {
    uint64_t previous_ms, average_time_ms;
    uint32_t previous_coul_time_seconds;
    int64_t previous_net_discharge_uah;
    int32_t samples_ma[10];
    int32_t average_charge_ma;
    uint32_t count, index;
    uint8_t initialized, valid;
};

void bky_battery_native_current_average_reset(
    struct bky_battery_native_current_average *state);
void bky_battery_native_current_average_sample(
    struct bky_battery_native_current_average *state,
    uint64_t now_ms, uint32_t coul_time_seconds,
    int64_t net_discharge_uah, int32_t native_current_ua);

#endif
