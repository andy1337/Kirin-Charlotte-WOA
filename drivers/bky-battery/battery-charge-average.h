// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_BATTERY_CHARGE_AVERAGE_H
#define BKY_BATTERY_CHARGE_AVERAGE_H
#include <stdint.h>

struct bky_charge_average {
    uint64_t baseline_ms;
    uint64_t previous_ms;
    uint64_t average_time_ms;
    uint64_t previous_out40;
    uint64_t previous_in40;
    int64_t baseline_net_discharge_uah;
    int32_t average_charge_ua;
    uint8_t initialized;
    uint8_t valid;
};

void bky_charge_average_reset(struct bky_charge_average *state);
void bky_charge_average_sample(struct bky_charge_average *state,
    uint64_t now_ms, uint64_t out40, uint64_t in40,
    int64_t net_discharge_uah);

#endif
