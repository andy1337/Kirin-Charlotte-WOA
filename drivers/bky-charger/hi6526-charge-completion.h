/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_CHARGE_COMPLETION_H
#define BKY_HI6526_CHARGE_COMPLETION_H
#include <stdint.h>
#include "hi6526-v510-setpoints.h"

/* Portable mirror of the board's single-battery full/recharge decisions.
 * It emits decisions only; the Windows owner must apply termination and the
 * 100ms software-recharge pulse through the verified charger lifecycle. */
struct bky_charge_completion_config {
    int32_t min_current_offset_ma;
    uint32_t full_check_times;
    uint32_t recharge_soc_max;
    uint32_t recharge_voltage_delta_mv;
    uint32_t recharge_capacity_percent;
    uint32_t recharge_max_times;
    uint8_t software_recharge_enabled;
    uint8_t night_time_enabled;
    uint8_t full_check_type; /* only native default/single-battery type 0 */
    uint32_t termination_error_cycles;
    uint8_t termination_error_decrease_cv,maintain_fcp_after_full;
};

struct bky_charge_completion_state {
    int32_t recharge_last_cc_mah;
    int64_t recharge_discharge_cc_mah;
    int32_t first_done_vbat_mv;
    int32_t first_done_cv_mv;
    uint32_t full_check_count;
    uint32_t recharge_count;
    uint8_t first_done;
    uint8_t smart_battery_was_done;
    uint32_t termination_error_count;
    uint8_t termination_initialized,termination_charge_allowed,decrease_cv;
};

struct bky_charge_completion_sample {
    int32_t current_now_ma; /* normalized positive while charging, as native */
    int32_t current_avg_ma;
    int32_t battery_voltage_mv;
    int32_t terminal_voltage_mv;
    int32_t coulomb_counter_mah;
    int32_t full_charge_capacity_mah;
    uint32_t iterm_ma;
    uint32_t capacity_soc;
    uint32_t unfiltered_soc;
    uint8_t currents_valid;
    uint8_t recharge_data_valid;
    uint8_t charge_enabled;
    uint8_t battery_present;
    uint8_t warm_triggered;
    uint8_t charge_done;
    uint8_t smart_battery;
    uint8_t charge_term_disabled;
    uint8_t night_time;
    uint8_t charger_state_valid,fcp_active,powerdown_charging;
};

/* Narrow entry point for boards that have real current/average, NTC presence
 * and charge-enable telemetry but do not yet expose native unfiltered SOC.
 * It runs only the native periodic full-current test; it cannot request
 * termination programming, software recharge, or FCP transitions. */
struct bky_charge_full_sample {
    int32_t current_now_ma,current_avg_ma;
    uint32_t iterm_ma;
    uint8_t currents_valid,charge_enabled,battery_present,warm_triggered;
};

enum bky_charge_completion_result {
    BKY_CHARGE_COMPLETION_OK,
    BKY_CHARGE_COMPLETION_ARGUMENT,
    BKY_CHARGE_COMPLETION_STALE,
    BKY_CHARGE_COMPLETION_UNSUPPORTED
};

struct bky_charge_completion_decision {
    uint32_t recharge_count;
    uint8_t battery_full;
    uint8_t termination_enable; /* upper request, NOT permission to write TERM_EN */
    uint8_t software_recharge_pulse;
    uint8_t charge_allowed,decrease_cv,return_fcp_to_5v;
};

/* Defaults from the exact running device tree and matching vendor source.
 * Callers may replace them only with a fresh board-policy snapshot. */
void bky_charge_completion_board_defaults(struct bky_charge_completion_config *);

enum bky_charge_completion_result bky_charge_completion_step(
    struct bky_charge_completion_state *state,
    const struct bky_charge_completion_config *config,
    const struct bky_charge_completion_sample *sample,
    struct bky_charge_completion_decision *decision);
enum bky_charge_completion_result bky_charge_completion_full_step(
    struct bky_charge_completion_state *state,
    const struct bky_charge_completion_config *config,
    const struct bky_charge_full_sample *sample,uint8_t *battery_full);

/* Native hi6526_set_term_enable additionally gates the upper full request.
 * cv_register is an actual CHG_FAST_VCHG_REG readback, not requested CV.
 * valid means ALL DPM/ACL/thermal/gauge/CV observations are fresh and their
 * transactions succeeded. ACL observation requires the vendor report-enable,
 * status read, report-enable sequence; never substitute an older fault word.
 * Chip thermal limiting here differs from the battery NTC warm vote above. */
struct bky_hi6526_termination_sample {
    int32_t battery_mv;
    uint8_t cv_register,dpm,acl,thermal,valid;
};
struct bky_hi6526_termination_plan {
    struct bky_hi6526_field field;
    uint32_t actual_cv_mv;
    uint8_t write_required;
};
enum bky_charge_completion_result bky_hi6526_termination_plan(
    uint8_t requested,uint8_t factory_override,
    const struct bky_hi6526_termination_sample *,
    struct bky_hi6526_termination_plan *);
/* Factory override preserves the native no-write behavior. A normal disable
 * needs no telemetry. A failed/stale enable leaves output unchanged; the I/O
 * owner must disable charging/termination through its safe exit, never reuse
 * a previous enable plan. This helper performs no bus transaction. */

/* All sample validity bits represent fresh observations from ONE native
 * monitor pass. Do not repeatedly count a cached BatteryClass status, use a
 * chip die-temperature bit as battery warm status, or substitute filtered SOC
 * for the unfiltered gauge value. This module preserves source decisions
 * (including its zero-FCC behavior); an I/O executor must independently reject
 * invalid FCC, stale votes and missing ownership before any recharge pulse.
 * Reset state when a physical charging session ends. No register I/O occurs. */

#endif
