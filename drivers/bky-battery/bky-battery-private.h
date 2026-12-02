// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_BATTERY_PRIVATE_H
#define BKY_BATTERY_PRIVATE_H

#include <stdint.h>

/* METHOD_BUFFERED, FILE_READ_ACCESS, FILE_DEVICE_BATTERY function 0x880.
 * This interface is for the in-box platform bus only. The implementation
 * rejects user-mode requestors even when they have read access. */
#define BKY_BATTERY_IOCTL_SNAPSHOT 0x00296200UL
#define BKY_BATTERY_PRIVATE_VERSION 2U
#define BKY_BATTERY_PRIVATE_TAG 0x594B4242U /* "BBKY" */

struct bky_battery_private_request {
    uint32_t size;
    uint32_t version;
    uint32_t tag;
    uint32_t reserved;
};

enum bky_battery_private_flags {
    BKY_BATTERY_PRIVATE_VALID = 1U << 0,
    BKY_BATTERY_PRIVATE_TEMPERATURE_VALID = 1U << 1,
    BKY_BATTERY_PRIVATE_CHARGE_AVERAGE_VALID = 1U << 2,
    BKY_BATTERY_PRIVATE_EXTERNAL_POWER = 1U << 3,
    BKY_BATTERY_PRIVATE_CHARGING = 1U << 4,
    BKY_BATTERY_PRIVATE_DISCHARGING = 1U << 5,
    BKY_BATTERY_PRIVATE_BATTERY_PRESENT = 1U << 6
};

/* All timestamps are monotonic interrupt-time units (100 ns), not wall time.
 * charge_average_ua is the vendor 10-point average, quantized to mA then
 * reported in microamp units; it is positive while charging. ABI v2. */
struct bky_battery_private_snapshot {
    uint32_t size;
    uint32_t version;
    uint32_t tag;
    uint32_t flags;
    uint64_t sequence;
    uint64_t sample_time_100ns;
    uint64_t temperature_time_100ns;
    uint64_t charge_average_time_100ns;
    uint64_t counter_out40;
    uint64_t counter_in40;
    int64_t net_discharge_uah;
    uint32_t voltage_mv;
    uint32_t remaining_uah;
    uint32_t full_uah;
    int32_t native_current_ua;
    int32_t charge_average_ua;
    int32_t temperature_deci_c;
    uint32_t temperature_adc;
    uint32_t power_state;
    uint32_t reserved[4];
};

#endif
