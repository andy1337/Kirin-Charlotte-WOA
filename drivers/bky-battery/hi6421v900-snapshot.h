// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_HI6421V900_SNAPSHOT_H
#define BKY_HI6421V900_SNAPSHOT_H
#include <stdint.h>
#include "hi6421v900-codec.h"

/* One shared bus lock must cover the whole snapshot. The adapter performs
 * only SID9/channel2 byte reads; it must bound each controller transaction.
 * No slave writes, counter reset, ADC selection or charger configuration. */
struct bky_gauge_bus {
    void *context;
    int (*acquire)(void *context);
    void (*release)(void *context);
    int (*read8)(void *context, uint16_t reg, uint8_t *value);
};
struct bky_gauge_snapshot {
    struct bky_gauge_counters counters;
    uint32_t voltage24, current24;
    uint16_t saved_ocv16;
    int16_t saved_ocv_temperature;
    uint8_t version, status0, ocv_level;
};
enum bky_gauge_read_result {
    BKY_GAUGE_OK, BKY_GAUGE_ARGUMENT, BKY_GAUGE_BUSY,
    BKY_GAUGE_IO_ERROR, BKY_GAUGE_UNSUPPORTED, BKY_GAUGE_UNSTABLE
};
/* Snapshot is telemetry, not an atomic ADC/counter sample or live SOC.
 * Output remains untouched on failure; successful acquisition always unlocks. */
enum bky_gauge_read_result bky_hi6421v900_snapshot(
    const struct bky_gauge_bus *bus, struct bky_gauge_snapshot *output);
#endif
