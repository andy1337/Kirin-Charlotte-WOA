// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_BATTERY_RUNTIME_H
#define BKY_BATTERY_RUNTIME_H
#include <stdint.h>
#define BKY_RUNTIME_UNKNOWN UINT32_MAX
/* Capacity in uAh; drain in uA (capacity units/hour). No assumed voltage.
 * Relative-unit semantics apply to explicit AtRate as well. */
struct bky_battery_runtime {
    uint64_t previous_ms, start_ms, window_ms;
    int64_t window_net_uah;
    int32_t drain_ua;
    uint32_t samples;
    unsigned active, ready, external_power;
};
void bky_battery_runtime_reset(struct bky_battery_runtime *state);
void bky_battery_runtime_sample(struct bky_battery_runtime *state,
    uint64_t now_ms, int64_t net_discharge_uah, int32_t native_current_ua,
    unsigned external_power, unsigned valid);
uint32_t bky_battery_runtime_seconds(const struct bky_battery_runtime *state,
    uint64_t now_ms, uint32_t remaining_uah, int32_t at_rate);
#endif
