/* SPDX-License-Identifier: GPL-2.0-only */
/* Generated from the supplied BKY vendor header and running board DT. */
#ifndef BKY_CHARGE_COMPLETION_BOARD_H
#define BKY_CHARGE_COMPLETION_BOARD_H
#define BKY_CHARGE_COMPLETION_BOARD_DEFAULTS { \
    .min_current_offset_ma = -10, \
    .full_check_times = 2, \
    .recharge_soc_max = 97, \
    .recharge_voltage_delta_mv = 20, \
    .recharge_capacity_percent = 1, \
    .recharge_max_times = 10, \
    .software_recharge_enabled = 1, \
    .night_time_enabled = 0, \
    .full_check_type = 0, \
    .termination_error_cycles = 120, \
    .termination_error_decrease_cv = 0, \
    .maintain_fcp_after_full = 0 \
}
#endif
