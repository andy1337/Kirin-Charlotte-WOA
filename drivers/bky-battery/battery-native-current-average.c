// SPDX-License-Identifier: GPL-2.0-only
/* Port of coul_calculate_iavg_ma/coul_get_battery_current_avg_ma from the
 * supplied Huawei coul_core sources. The Windows battery sampler uses the
 * board's normal 20s SOC cadence and derives each later input from integrated
 * counter delta/time, as calculate_soc_params does. */
#include "battery-native-current-average.h"

#define NATIVE_SAMPLE_MS UINT64_C(20000)
#define MAX_SAMPLE_GAP_MS UINT64_C(60000)
#define MAX_CURRENT_UA INT64_C(20000000)
#define RING_SIZE 10U
#define VALID_AFTER 6U

void bky_battery_native_current_average_reset(
    struct bky_battery_native_current_average *s)
{
    if (!s) return;
    struct bky_battery_native_current_average empty = {0};
    *s = empty;
}

static int64_t divide_round_closest(int64_t value, uint32_t divisor)
{
    int64_t half = (int64_t)divisor / 2;
    return value < 0 ? (value - half) / (int64_t)divisor :
        (value + half) / (int64_t)divisor;
}

static int within_current(int64_t value)
{
    return value >= -MAX_CURRENT_UA && value <= MAX_CURRENT_UA;
}

static void begin(struct bky_battery_native_current_average *s,
    uint64_t now_ms, uint32_t coul_time_seconds,
    int64_t net_discharge_uah, int32_t native_current_ua)
{
    s->previous_ms = now_ms;
    s->previous_coul_time_seconds = coul_time_seconds;
    s->previous_net_discharge_uah = net_discharge_uah;
    s->initialized = 1;
    /* Native coul_core uses instantaneous gauge current on its first work
     * pass, then counter/time-derived current on later passes. */
    s->samples_ma[0] = native_current_ua / 1000;
    s->count = 1;
    s->index = 1;
}

void bky_battery_native_current_average_sample(
    struct bky_battery_native_current_average *s, uint64_t now_ms,
    uint32_t coul_time_seconds, int64_t net_discharge_uah,
    int32_t native_current_ua)
{
    uint64_t elapsed;
    int64_t delta, current_ua, sum = 0;
    uint32_t coul_elapsed;
    if (!s) return;
    if (!within_current(native_current_ua) ||
        net_discharge_uah < -INT64_C(1000000000) ||
        net_discharge_uah > INT64_C(1000000000)) {
        bky_battery_native_current_average_reset(s);
        return;
    }
    if (!s->initialized) {
        begin(s, now_ms, coul_time_seconds, net_discharge_uah, native_current_ua);
        return;
    }
    if (now_ms <= s->previous_ms) {
        bky_battery_native_current_average_reset(s);
        begin(s, now_ms, coul_time_seconds, net_discharge_uah, native_current_ua);
        return;
    }
    elapsed = now_ms - s->previous_ms;
    if (elapsed < NATIVE_SAMPLE_MS) return;
    if (elapsed > MAX_SAMPLE_GAP_MS) {
        bky_battery_native_current_average_reset(s);
        begin(s, now_ms, coul_time_seconds, net_discharge_uah, native_current_ua);
        return;
    }
    if ((s->previous_net_discharge_uah < 0 &&
         net_discharge_uah > INT64_MAX + s->previous_net_discharge_uah) ||
        (s->previous_net_discharge_uah > 0 &&
         net_discharge_uah < INT64_MIN + s->previous_net_discharge_uah)) {
        bky_battery_native_current_average_reset(s);
        return;
    }
    delta = net_discharge_uah - s->previous_net_discharge_uah;
    coul_elapsed = coul_time_seconds - s->previous_coul_time_seconds;
    /* coul_core uses the hardware Coulomb timer's integer-second delta. A
     * reset/non-advancing timer falls back to the instantaneous gauge current. */
    if (coul_elapsed && coul_elapsed <= 60U &&
        delta <= INT64_MAX / INT64_C(3600) &&
        delta >= INT64_MIN / INT64_C(3600))
        current_ua = delta * INT64_C(3600) / coul_elapsed;
    else
        current_ua = native_current_ua;
    if (!within_current(current_ua)) {
        bky_battery_native_current_average_reset(s);
        return;
    }
    s->samples_ma[s->index] = (int32_t)(current_ua / 1000);
    s->index = (s->index + 1U) % RING_SIZE;
    if (s->count < RING_SIZE) s->count++;
    s->previous_ms = now_ms;
    s->previous_coul_time_seconds = coul_time_seconds;
    s->previous_net_discharge_uah = net_discharge_uah;

    for (uint32_t i = 0; i < s->count; ++i) sum += s->samples_ma[i];
    int32_t native_average_ma = (int32_t)divide_round_closest(sum, s->count);
    if (s->count > VALID_AFTER) {
        /* coul_calculate_iavg_ma stores native discharge sign; the exported
         * battery_current_avg flips it for charge-policy consumers. */
        s->average_charge_ma = -native_average_ma;
        s->average_time_ms = now_ms;
        s->valid = 1;
    }
}
