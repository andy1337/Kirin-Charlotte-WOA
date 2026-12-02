/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_FCP_CHARGE_PLAN_H
#define BKY_HI6526_FCP_CHARGE_PLAN_H
#include "adapter-fcp-scp.h"
#include "charge-core-policy.h"
#include "hi6526-v510-setpoints.h"

enum bky_fcp_charge_plan_result {
    BKY_FCP_CHARGE_PLAN_OK,
    BKY_FCP_CHARGE_PLAN_ARGUMENT,
    BKY_FCP_CHARGE_PLAN_STALE,
    BKY_FCP_CHARGE_PLAN_SOURCE,
    BKY_FCP_CHARGE_PLAN_POLICY,
    BKY_FCP_CHARGE_PLAN_OWNER,
    BKY_FCP_CHARGE_PLAN_ENCODING
};

struct bky_fcp_charge_plan_request {
    uint64_t now_us, source_completed_us, battery_completed_us;
    uint32_t vbus_mv, vusb_mv, battery_mv;
    uint32_t board_input_ma, board_charge_ma, current_bias_ma, terminal_ma;
    struct bky_hi6526_input_context input_context;
    const struct bky_fcp_caps *caps;
    const struct bky_charge_core_decision *policy;
    /* These are independent, fresh platform votes; a policy result alone is
     * not permission to activate a power path or charge a cell. */
    uint8_t fcp_9v_ready, protocol_owned, all_votes_valid;
    uint8_t battery_present, temperature_valid, fault_free, normal_path_idle;
};

#define BKY_FCP_CHARGE_PLAN_FIELDS 6U
struct bky_fcp_charge_plan {
    struct bky_hi6526_field fields[BKY_FCP_CHARGE_PLAN_FIELDS];
    uint32_t input_limit_ma, charge_limit_ma, terminal_voltage_mv;
    uint32_t adapter_power_ma, policy_dpm_mv_unapplied;
    uint8_t count;
};

/* Pure plan only: no register I/O, source request, charge enable or watchdog.
 * The consumer applies/readbacks IIN, ICHG, CV, ITERM, termination-disable,
 * rechecks every safety vote, then applies the final CHG_EN field. The native
 * board's set_dpm_voltage callback is a no-op, so the returned core DPM value
 * is diagnostic only and must not be mistaken for a programmed threshold. */
enum bky_fcp_charge_plan_result bky_hi6526_fcp_charge_plan(
    const struct bky_fcp_charge_plan_request *, struct bky_fcp_charge_plan *);
#endif
