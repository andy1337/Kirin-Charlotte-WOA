// SPDX-License-Identifier: GPL-2.0-only
#include "battery-runtime.h"
#define MIN_DRAIN_UA 20000
#define MAX_DRAIN_UA 20000000
#define MAX_GAP_MS 20000
#define WINDOW_MS 30000

void bky_battery_runtime_reset(struct bky_battery_runtime *s)
{
    if (s) { struct bky_battery_runtime empty = {0}; *s = empty; }
}
void bky_battery_runtime_sample(struct bky_battery_runtime *s, uint64_t now,
    int64_t net, int32_t current, unsigned online, unsigned valid)
{
    uint64_t dt;
    int64_t rate;
    if (!s) return;
    if (!valid || net < -1000000000LL || net > 1000000000LL ||
        current <= MIN_DRAIN_UA || current > MAX_DRAIN_UA) {
        bky_battery_runtime_reset(s); return;
    }
    if (!s->active || now <= s->previous_ms ||
        now - s->previous_ms > MAX_GAP_MS || online != s->external_power) {
        bky_battery_runtime_reset(s);
        s->active = 1; s->start_ms = s->window_ms = s->previous_ms = now;
        s->window_net_uah = net; s->external_power = online;
        s->drain_ua = current; s->samples = 1; return;
    }
    s->previous_ms = now;
    s->samples++;
    dt = now - s->window_ms;
    if (dt < WINDOW_MS) return;
    /* Integrated charge over thirty seconds avoids an instantaneous load
     * spike turning into a wildly changing whole-battery lifetime. Counter
     * reset/wrap, failed samples and D0 transitions discard the history. */
    rate = (net - s->window_net_uah) * 3600000LL / (int64_t)dt;
    if (rate <= MIN_DRAIN_UA || rate > MAX_DRAIN_UA) {
        bky_battery_runtime_reset(s); return;
    }
    if (!s->ready) s->drain_ua = (int32_t)rate;
    else s->drain_ua += (int32_t)((rate - s->drain_ua) / 2);
    s->ready = 1;
    s->window_ms = now; s->window_net_uah = net;
}
uint32_t bky_battery_runtime_seconds(const struct bky_battery_runtime *s,
    uint64_t now, uint32_t remaining, int32_t at_rate)
{
    uint64_t seconds;
    int64_t drain;
    if (remaining == UINT32_MAX || remaining > 20000000U ||
        at_rate > 0 || at_rate == INT32_MIN) return BKY_RUNTIME_UNKNOWN;
    if (at_rate < 0) drain = -(int64_t)at_rate;
    else {
        if (!s || !s->active || !s->ready || now < s->previous_ms ||
            now - s->previous_ms > MAX_GAP_MS) return BKY_RUNTIME_UNKNOWN;
        drain = s->drain_ua;
    }
    /* Explicit AtRate describes the caller's hypothetical workload; do not
     * impose the measured-current idle band on that requested calculation. */
    if (!at_rate && (drain <= MIN_DRAIN_UA || drain > MAX_DRAIN_UA))
        return BKY_RUNTIME_UNKNOWN;
    seconds = (uint64_t)remaining * 3600 / (uint64_t)drain;
    return seconds < UINT32_MAX ? (uint32_t)seconds : BKY_RUNTIME_UNKNOWN;
}
