// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_BATTERY_MODEL_H
#define BKY_BATTERY_MODEL_H
#include <stdint.h>
#include "hi6421v900-snapshot.h"
struct bky_battery_model {
    int temperatures_c[6], fcc_mah[6], percent[29], ocv_mv[29][6];
    int cycle_x[11], cycle_y[11];
};
struct bky_battery_estimate {
    uint32_t full_uah, remaining_uah, permille;
    int32_t voltage_uv, native_current_ua, reference_temperature_deci_c;
    int64_t net_discharge_uah;
    uint8_t external_power;
};
/* Vendor OCV/coulomb baseline, not the complete Linux smoothing/UUC/thermal
 * policy. OCV temperature is a reference temperature, NEVER live battery
 * temperature. Capacity is relative charge, not fabricated watt-hours. */
int bky_battery_ocv_permille(unsigned model, int temperature_deci_c, int ocv_mv);
int bky_battery_fcc_mah(unsigned model, int temperature_deci_c, int cycles);
int bky_battery_estimate(const struct bky_gauge_snapshot *snapshot,
    const struct bky_gauge_calibration *calibration, unsigned model, int cycles,
    struct bky_battery_estimate *output);
#endif
