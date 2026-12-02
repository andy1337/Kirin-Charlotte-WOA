/* SPDX-License-Identifier: MIT */
#ifndef BKY_TOUCH_TRACKER_H
#define BKY_TOUCH_TRACKER_H
#include "nb1-experimental.h"
#define BKY_TOUCH_REPORT_BYTES (1 + 6 * BKY_TOUCH_CONTACTS + 2 + 1)
struct bky_touch_slot {
    uint64_t seen_us;
    uint64_t motion_us; // Last measured motion; survives brief slowdown/reversal.
    int32_t vx, vy; // Last measured velocity in pixels/second, bounded.
    uint16_t x, y;
    uint8_t active, id;
};
struct bky_touch_tracker {
    struct bky_touch_slot slot[BKY_TOUCH_CONTACTS];
    uint8_t next_id;
};
/* Copy committed state before calling; commit only after HID submission succeeds.
 * All liftoffs retain their last reported coordinates and identity. */
void bky_touch_update(struct bky_touch_tracker *state,
                      const struct bky_nb1_contacts *contacts, uint64_t now_us,
                      uint8_t report[BKY_TOUCH_REPORT_BYTES]);
void bky_touch_release(struct bky_touch_tracker *state, uint64_t now_us,
                       uint8_t report[BKY_TOUCH_REPORT_BYTES]);
#endif
