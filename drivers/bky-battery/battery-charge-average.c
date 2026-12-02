// SPDX-License-Identifier: GPL-2.0-only
#include "battery-charge-average.h"

#define COUNTER40_MAX UINT64_C(0xffffffffff)
#define MAX_INTERVAL_MS 20000U
#define MIN_WINDOW_MS 30000U
#define MAX_CURRENT_UA 20000000

void bky_charge_average_reset(struct bky_charge_average *s)
{
    if (s) {
        s->baseline_ms = 0;
        s->previous_ms = 0;
        s->average_time_ms = 0;
        s->previous_out40 = 0;
        s->previous_in40 = 0;
        s->baseline_net_discharge_uah = 0;
        s->average_charge_ua = 0;
        s->initialized = 0;
        s->valid = 0;
    }
}

void bky_charge_average_sample(struct bky_charge_average *s,
    uint64_t now_ms, uint64_t out40, uint64_t in40,
    int64_t net_discharge_uah)
{
    uint64_t elapsed;
    int64_t delta_uah, scaled;
    if (!s) return;
    if (out40 > COUNTER40_MAX || in40 > COUNTER40_MAX) goto reset;
    if (!s->initialized) {
        s->baseline_ms = s->previous_ms = now_ms;
        s->previous_out40 = out40;
        s->previous_in40 = in40;
        s->baseline_net_discharge_uah = net_discharge_uah;
        s->average_charge_ua = 0;
        s->initialized = 1;
        s->valid = 0;
        return;
    }
    if (now_ms <= s->previous_ms || now_ms - s->previous_ms > MAX_INTERVAL_MS ||
        out40 < s->previous_out40 || in40 < s->previous_in40 ||
        now_ms < s->baseline_ms)
        goto reset;

    s->previous_ms = now_ms;
    s->previous_out40 = out40;
    s->previous_in40 = in40;
    elapsed = now_ms - s->baseline_ms;
    if (elapsed < MIN_WINDOW_MS) return;

    if ((s->baseline_net_discharge_uah < 0 &&
         net_discharge_uah > INT64_MAX + s->baseline_net_discharge_uah) ||
        (s->baseline_net_discharge_uah > 0 &&
         net_discharge_uah < INT64_MIN + s->baseline_net_discharge_uah))
        goto reset;
    delta_uah = net_discharge_uah - s->baseline_net_discharge_uah;
    /* Convert the signed net-discharge delta to positive-while-charging uA. */
    if (delta_uah == INT64_MIN || delta_uah > INT64_MAX / 3600000LL ||
        delta_uah < INT64_MIN / 3600000LL) goto reset;
    scaled = -delta_uah * 3600000LL;
    scaled /= (int64_t)elapsed;
    if (scaled < -MAX_CURRENT_UA || scaled > MAX_CURRENT_UA) goto reset;

    s->average_charge_ua = (int32_t)scaled;
    s->average_time_ms = now_ms;
    s->valid = 1;
    s->baseline_ms = now_ms;
    s->baseline_net_discharge_uah = net_discharge_uah;
    return;

reset:
    bky_charge_average_reset(s);
}
