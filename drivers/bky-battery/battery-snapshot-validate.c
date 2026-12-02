// SPDX-License-Identifier: GPL-2.0-only
#include "battery-snapshot-validate.h"

#define SAMPLE_MAX_AGE_100NS UINT64_C(150000000)
#define TEMPERATURE_MAX_AGE_100NS UINT64_C(200000000)
#define AVERAGE_MAX_AGE_100NS UINT64_C(450000000)
#define MAX_CURRENT_UA 20000000

enum bky_battery_snapshot_error bky_battery_snapshot_validate(
    const struct bky_battery_private_snapshot *s, uint64_t now)
{
    const uint32_t known = BKY_BATTERY_PRIVATE_VALID |
        BKY_BATTERY_PRIVATE_TEMPERATURE_VALID | BKY_BATTERY_PRIVATE_CHARGE_AVERAGE_VALID |
        BKY_BATTERY_PRIVATE_EXTERNAL_POWER | BKY_BATTERY_PRIVATE_CHARGING |
        BKY_BATTERY_PRIVATE_DISCHARGING | BKY_BATTERY_PRIVATE_BATTERY_PRESENT;
    if (!s) return BKY_BATTERY_SNAPSHOT_ARGUMENT;
    if (s->size != sizeof(*s) || s->version != BKY_BATTERY_PRIVATE_VERSION ||
        s->tag != BKY_BATTERY_PRIVATE_TAG || !(s->flags & BKY_BATTERY_PRIVATE_VALID) ||
        (s->flags & ~known))
        return BKY_BATTERY_SNAPSHOT_ABI;
    if (!s->sample_time_100ns || now < s->sample_time_100ns ||
        now - s->sample_time_100ns > SAMPLE_MAX_AGE_100NS ||
        !s->temperature_time_100ns || now < s->temperature_time_100ns ||
        now - s->temperature_time_100ns > TEMPERATURE_MAX_AGE_100NS)
        return BKY_BATTERY_SNAPSHOT_STALE;
    if (!(s->flags & BKY_BATTERY_PRIVATE_EXTERNAL_POWER)) return BKY_BATTERY_SNAPSHOT_MISSING_SOURCE;
    if (!(s->flags & BKY_BATTERY_PRIVATE_BATTERY_PRESENT)) return BKY_BATTERY_SNAPSHOT_MISSING_BATTERY;
    if (!(s->flags & BKY_BATTERY_PRIVATE_TEMPERATURE_VALID)) return BKY_BATTERY_SNAPSHOT_MISSING_TEMPERATURE;
    if (s->voltage_mv < 2500 || s->voltage_mv > 4700 || !s->full_uah ||
        s->remaining_uah > s->full_uah || s->native_current_ua < -MAX_CURRENT_UA ||
        s->native_current_ua > MAX_CURRENT_UA || s->temperature_deci_c < -100 ||
        s->temperature_deci_c > 800)
        return BKY_BATTERY_SNAPSHOT_RANGE;
    return BKY_BATTERY_SNAPSHOT_OK;
}

int bky_battery_snapshot_average_fresh(
    const struct bky_battery_private_snapshot *s, uint64_t now)
{
    return s && (s->flags & BKY_BATTERY_PRIVATE_CHARGE_AVERAGE_VALID) &&
        s->charge_average_time_100ns && now >= s->charge_average_time_100ns &&
        now - s->charge_average_time_100ns <= AVERAGE_MAX_AGE_100NS &&
        s->charge_average_ua >= -MAX_CURRENT_UA &&
        s->charge_average_ua <= MAX_CURRENT_UA;
}
