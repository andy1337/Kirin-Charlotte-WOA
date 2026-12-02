// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_BATTERY_SNAPSHOT_VALIDATE_H
#define BKY_BATTERY_SNAPSHOT_VALIDATE_H
#include "bky-battery-private.h"

enum bky_battery_snapshot_error {
    BKY_BATTERY_SNAPSHOT_OK,
    BKY_BATTERY_SNAPSHOT_ARGUMENT,
    BKY_BATTERY_SNAPSHOT_ABI,
    BKY_BATTERY_SNAPSHOT_STALE,
    BKY_BATTERY_SNAPSHOT_MISSING_SOURCE,
    BKY_BATTERY_SNAPSHOT_MISSING_BATTERY,
    BKY_BATTERY_SNAPSHOT_MISSING_TEMPERATURE,
    BKY_BATTERY_SNAPSHOT_RANGE
};

enum bky_battery_snapshot_error bky_battery_snapshot_validate(
    const struct bky_battery_private_snapshot *sample, uint64_t now_100ns);
int bky_battery_snapshot_average_fresh(
    const struct bky_battery_private_snapshot *sample, uint64_t now_100ns);

#endif
