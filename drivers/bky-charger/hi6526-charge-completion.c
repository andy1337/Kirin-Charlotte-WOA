/* SPDX-License-Identifier: GPL-2.0-only */
/* Huawei huawei_charger.c charge_check_charging_full and
 * charge_recharge_check decision logic, adapted as a no-I/O state machine.
 * Board DT values and exact vendor thresholds must be supplied by the owner. */
#include "hi6526-charge-completion.h"

#include "charge-completion-board.h"

enum bky_charge_completion_result bky_hi6526_termination_plan(
    uint8_t requested,uint8_t factory_override,
    const struct bky_hi6526_termination_sample *in,
    struct bky_hi6526_termination_plan *out)
{
    struct bky_hi6526_termination_plan plan = {{0x281,2,1,0},0,0};
    if (!out || requested>1 || factory_override>1)
        return BKY_CHARGE_COMPLETION_ARGUMENT;
    if (factory_override) {
        *out=plan;
        return BKY_CHARGE_COMPLETION_OK;
    }
    plan.write_required=1;
    if (requested) {
        if (!in || in->dpm>1 || in->acl>1 || in->thermal>1 || in->valid>1 ||
            in->battery_mv<0 || in->battery_mv>20000)
            return BKY_CHARGE_COMPLETION_ARGUMENT;
        if (!in->valid)return BKY_CHARGE_COMPLETION_STALE;
        plan.actual_cv_mv=(((in->cv_register&0x7cU)>>2)*16600U+4000000U)/1000U;
        plan.field.value=(uint8_t)(!in->dpm && !in->acl && !in->thermal &&
            in->battery_mv>=(int32_t)plan.actual_cv_mv-100);
    }
    *out=plan;
    return BKY_CHARGE_COMPLETION_OK;
}

void bky_charge_completion_board_defaults(struct bky_charge_completion_config *out)
{
    if (out)*out=(struct bky_charge_completion_config)BKY_CHARGE_COMPLETION_BOARD_DEFAULTS;
}

static int valid_flag(uint8_t value) { return value <= 1; }

static int valid_config(const struct bky_charge_completion_config *c)
{
    return c && c->full_check_type <= 1 && c->full_check_times &&
        c->full_check_times <= 100 && c->recharge_soc_max <= 100 &&
        c->recharge_voltage_delta_mv <= 1000 &&
        c->recharge_capacity_percent <= 100 && c->recharge_max_times <= 100 &&
        c->termination_error_cycles && c->termination_error_cycles<=100000 &&
        valid_flag(c->termination_error_decrease_cv) && valid_flag(c->maintain_fcp_after_full) &&
        valid_flag(c->software_recharge_enabled) && valid_flag(c->night_time_enabled);
}

static int valid_sample(const struct bky_charge_completion_sample *s)
{
    return s && valid_flag(s->currents_valid) && valid_flag(s->recharge_data_valid) &&
        valid_flag(s->charge_enabled) && valid_flag(s->battery_present) &&
        valid_flag(s->warm_triggered) && valid_flag(s->charge_done) &&
        valid_flag(s->smart_battery) && valid_flag(s->charge_term_disabled) &&
        valid_flag(s->night_time) && valid_flag(s->charger_state_valid) &&
        valid_flag(s->fcp_active) && valid_flag(s->powerdown_charging) && s->capacity_soc <= 100 &&
        s->unfiltered_soc <= 100 && s->iterm_ma <= 20000 &&
        s->battery_voltage_mv >= 0 && s->battery_voltage_mv <= 20000 &&
        s->terminal_voltage_mv >= 0 && s->terminal_voltage_mv <= 20000 &&
        s->full_charge_capacity_mah >= 0;
}

static int64_t discharge_cc(struct bky_charge_completion_state *s, int32_t cc)
{
    if (cc > s->recharge_last_cc_mah) {
        s->recharge_discharge_cc_mah += (int64_t)cc - s->recharge_last_cc_mah;
        s->recharge_last_cc_mah = cc;
    } else if ((cc < s->recharge_last_cc_mah) && (cc < 5) && (cc > -5)) {
        /* Native coulomb driver can refresh its counter from OCV near zero. */
        s->recharge_last_cc_mah = cc;
    }
    return s->recharge_discharge_cc_mah;
}

static void full_check(struct bky_charge_completion_state *st,
    const struct bky_charge_completion_config *cfg,
    const struct bky_charge_completion_sample *in, uint8_t *full)
{
    int term_allow;
    *full = 0;
    /* The native checker returns without changing its count in these cases. */
    if (!in->charge_enabled || !in->battery_present)
        return;

    term_allow = ((in->current_now_ma > cfg->min_current_offset_ma) &&
        (in->current_avg_ma > cfg->min_current_offset_ma)) || in->warm_triggered;
    if (term_allow && (in->current_now_ma < (int32_t)in->iterm_ma) &&
        (in->current_avg_ma < (int32_t)in->iterm_ma)) {
        if (st->full_check_count < cfg->full_check_times + 1)
            st->full_check_count++;
        if (st->full_check_count > cfg->full_check_times) {
            st->full_check_count = cfg->full_check_times;
            *full = 1;
        }
    } else {
        st->full_check_count = 0;
    }
}

enum bky_charge_completion_result bky_charge_completion_full_step(
    struct bky_charge_completion_state *state,
    const struct bky_charge_completion_config *config,
    const struct bky_charge_full_sample *sample,uint8_t *battery_full)
{
    struct bky_charge_completion_state next;
    struct bky_charge_completion_sample native={0};
    uint8_t full=0;
    if(!state || !valid_config(config) || !sample || !battery_full ||
       sample->currents_valid>1 || sample->charge_enabled>1 ||
       sample->battery_present>1 || sample->warm_triggered>1 ||
       sample->current_now_ma < -20000 || sample->current_now_ma > 20000 ||
       sample->current_avg_ma < -20000 || sample->current_avg_ma > 20000 ||
       sample->iterm_ma>20000)
        return BKY_CHARGE_COMPLETION_ARGUMENT;
    if(config->full_check_type!=0)return BKY_CHARGE_COMPLETION_UNSUPPORTED;
    if(!sample->currents_valid)return BKY_CHARGE_COMPLETION_STALE;
    native.current_now_ma=sample->current_now_ma;
    native.current_avg_ma=sample->current_avg_ma;
    native.iterm_ma=sample->iterm_ma;
    native.charge_enabled=sample->charge_enabled;
    native.battery_present=sample->battery_present;
    native.warm_triggered=sample->warm_triggered;
    next=*state;
    full_check(&next,config,&native,&full);
    state->full_check_count=next.full_check_count;
    *battery_full=full;
    return BKY_CHARGE_COMPLETION_OK;
}

static void recharge_check(struct bky_charge_completion_state *st,
    const struct bky_charge_completion_config *cfg,
    const struct bky_charge_completion_sample *in, uint8_t *pulse)
{
    int64_t discharged;
    *pulse = 0;
    if (!in->charger_state_valid || !cfg->software_recharge_enabled || !in->charge_enabled ||
        in->warm_triggered || !in->battery_present ||
        (cfg->night_time_enabled && in->night_time) ||
        st->recharge_count >= cfg->recharge_max_times)
        return;

    if (in->smart_battery) {
        if (st->smart_battery_was_done && !in->charge_done) {
            st->recharge_count++;
            *pulse = 1;
        }
        st->smart_battery_was_done = in->charge_done;
        return;
    }

    if (!in->charge_done) {
        st->first_done = 0;
        return;
    }
    if (!in->recharge_data_valid)
        return;

    if (!st->first_done) {
        st->first_done = 1;
        st->first_done_vbat_mv = in->battery_voltage_mv;
        st->first_done_cv_mv = in->terminal_voltage_mv;
        st->recharge_last_cc_mah = 0;
        st->recharge_discharge_cc_mah = 0;
        return;
    }
    if (st->first_done_cv_mv != in->terminal_voltage_mv) {
        st->first_done = 0;
        return;
    }
    if (in->unfiltered_soc > cfg->recharge_soc_max ||
        (st->first_done_cv_mv - in->battery_voltage_mv) < (int32_t)cfg->recharge_voltage_delta_mv ||
        (st->first_done_vbat_mv - in->battery_voltage_mv) < (int32_t)cfg->recharge_voltage_delta_mv)
        return;

    discharged = discharge_cc(st, in->coulomb_counter_mah);
    if (in->full_charge_capacity_mah &&
        ((discharged * 100 / in->full_charge_capacity_mah) < cfg->recharge_capacity_percent))
        return;

    st->recharge_count++;
    *pulse = 1;
}

static void termination_check(struct bky_charge_completion_state *st,
    const struct bky_charge_completion_config *cfg,
    const struct bky_charge_completion_sample *in, uint8_t full)
{
    if (!st->termination_initialized) {
        st->termination_initialized=1;
        st->termination_charge_allowed=1;
    }
    if (!in->charger_state_valid)return;
    if (in->capacity_soc<100) {
        st->termination_charge_allowed=1;st->decrease_cv=0;st->termination_error_count=0;
    } else if (full && !in->charge_done && st->termination_charge_allowed) {
        if(st->termination_error_count<cfg->termination_error_cycles)
            st->termination_error_count++;
        if(st->termination_error_count>=cfg->termination_error_cycles) {
            if(cfg->termination_error_decrease_cv && !in->warm_triggered)st->decrease_cv=1;
            else st->termination_charge_allowed=0;
        }
    } else st->termination_error_count=0;
}

enum bky_charge_completion_result bky_charge_completion_step(
    struct bky_charge_completion_state *state,
    const struct bky_charge_completion_config *config,
    const struct bky_charge_completion_sample *sample,
    struct bky_charge_completion_decision *decision)
{
    struct bky_charge_completion_state next;
    struct bky_charge_completion_decision out = {0};
    if (!state || !valid_config(config) || !valid_sample(sample) || !decision)
        return BKY_CHARGE_COMPLETION_ARGUMENT;
    if (config->full_check_type != 0)
        return BKY_CHARGE_COMPLETION_UNSUPPORTED;
    if (!sample->currents_valid)
        return BKY_CHARGE_COMPLETION_STALE;

    next = *state;
    full_check(&next, config, sample, &out.battery_full);
    out.termination_enable = (uint8_t)(out.battery_full && !sample->charge_term_disabled);
    termination_check(&next,config,sample,out.battery_full);
    out.charge_allowed=next.termination_charge_allowed;out.decrease_cv=next.decrease_cv;
    out.return_fcp_to_5v=(uint8_t)(out.battery_full && sample->capacity_soc==100 && sample->fcp_active &&
        (!config->maintain_fcp_after_full || sample->powerdown_charging));
    /* A real CHRG_DONE->not-done transition resets the captured CV even if
     * the later coulomb sample is unavailable. Never reuse a previous full
     * cycle's baseline after data recovers. */
    recharge_check(&next, config, sample, &out.software_recharge_pulse);
    out.recharge_count = next.recharge_count;
    *state = next;
    *decision = out;
    return BKY_CHARGE_COMPLETION_OK;
}
