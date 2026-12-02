// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_HI6421V900_CODEC_H
#define BKY_HI6421V900_CODEC_H
#include <stdint.h>

// Native calibration units: gain in parts per million, offsets in uV/uA,
// sense resistance in microohms. Callers must supply board calibration;
// this interface does not select defaults or claim they are calibrated.
struct bky_gauge_calibration {
    int32_t voltage_gain_ppm;
    int32_t voltage_offset_uv;
    int32_t current_gain_ppm;
    int32_t current_offset_ua;
    uint32_t sense_uohm;
};
struct bky_gauge_electrical {
    int32_t voltage_uv;
    int32_t current_ua; // Native sign: bit23 set -> negative, before OS policy.
};
// Return1 only for a valid conversion. Invalid input leaves output untouched.
// No capacity/SOC, temperature, charging decision or hardware writes.
int bky_hi6421v900_decode(uint32_t voltage24, uint32_t current24,
    const struct bky_gauge_calibration *calibration,
    struct bky_gauge_electrical *output);

struct bky_gauge_counters {
    uint64_t out40;
    uint64_t in40;
    uint32_t discharge_seconds;
    uint32_t charge_seconds;
};
// Absolute integrated net discharge, not remaining capacity or percentage.
// Keep native V900 division order and time-integrated current offset. No
// hardware counter reset, wrap inference, charger decision or SOC policy.
int bky_hi6421v900_counter_uah(const struct bky_gauge_counters *counters,
    const struct bky_gauge_calibration *calibration, int64_t *net_discharge_uah);
// Native saved OCV is 15 bits plus INVALID_TO_UPDATE_FCC in bit15. This
// scalar conversion does not establish OCV age/validity or live percentage.
int bky_hi6421v900_ocv_uv(uint32_t saved_ocv16,
    const struct bky_gauge_calibration *calibration, int32_t *voltage_uv);
#endif
