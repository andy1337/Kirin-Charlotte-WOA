/* SPDX-License-Identifier: GPL-2.0-only */
/* Native charging_core FCP ceilings + V510 setpoint encoders. Planning only. */
#include "hi6526-fcp-charge-plan.h"

static uint32_t min_u32(uint32_t a,uint32_t b) { return a<b?a:b; }
static uint32_t delta_u32(uint32_t a,uint32_t b) { return a>b?a-b:b-a; }

enum bky_fcp_charge_plan_result bky_hi6526_fcp_charge_plan(
    const struct bky_fcp_charge_plan_request *r, struct bky_fcp_charge_plan *out)
{
    if (!r || !out || !r->caps || !r->policy || !r->now_us ||
        !r->board_input_ma || !r->board_charge_ma || !r->terminal_ma ||
        r->fcp_9v_ready>1 || r->protocol_owned>1 || r->all_votes_valid>1 ||
        r->battery_present>1 || r->temperature_valid>1 || r->fault_free>1 ||
        r->normal_path_idle>1)
        return BKY_FCP_CHARGE_PLAN_ARGUMENT;

    if (!r->source_completed_us || !r->battery_completed_us ||
        r->now_us<r->source_completed_us || r->now_us<r->battery_completed_us ||
        r->now_us-r->source_completed_us>3000000 ||
        r->now_us-r->battery_completed_us>3000000)
        return BKY_FCP_CHARGE_PLAN_STALE;

    if (!r->fcp_9v_ready || !r->protocol_owned || !r->all_votes_valid ||
        !r->battery_present || !r->temperature_valid || !r->fault_free ||
        !r->normal_path_idle)
        return BKY_FCP_CHARGE_PLAN_OWNER;

    if (!r->caps->valid || !r->caps->count || r->caps->count>3 ||
        !r->caps->power_mw || !r->policy->charge.enabled ||
        !r->policy->charge.limit.input_ma || !r->policy->charge.limit.charge_ma ||
        !r->policy->charge.limit.voltage_mv || !r->policy->dpm_mv)
        return BKY_FCP_CHARGE_PLAN_POLICY;

    unsigned has9=0;
    for (unsigned i=0;i<r->caps->count;i++) has9|=r->caps->voltage_mv[i]==9000;
    if (!has9 || r->vbus_mv<=8500 || r->vbus_mv>=9500 ||
        r->vusb_mv<=8500 || r->vusb_mv>=9500 ||
        r->battery_mv<2500 || r->battery_mv>4700 ||
        r->input_context.vbus_mv<8500 || r->input_context.vbus_mv>9500 ||
        delta_u32(r->input_context.vbus_mv,r->vbus_mv)>500 ||
        r->board_input_ma>5000 || r->board_charge_ma>5000 ||
        r->current_bias_ma>400 || r->policy->charge.limit.voltage_mv>4516)
        return BKY_FCP_CHARGE_PLAN_SOURCE;

    /* Bound the input request by the adapter's advertised power at the
     * measured bus voltage, then by native FCP board and charging-core votes. */
    uint32_t power_ma=(uint32_t)(((uint64_t)r->caps->power_mw*1000U)/r->vbus_mv);
    uint32_t input_ma=min_u32(power_ma,r->board_input_ma);
    input_ma=min_u32(input_ma,r->policy->charge.limit.input_ma);
    uint32_t charge_ma=min_u32(r->board_charge_ma,r->policy->charge.limit.charge_ma);
    uint32_t voltage_mv=r->policy->charge.limit.voltage_mv;
    /* Refuse votes below the encoder's minimum physical setting. Clamping
     * those upward would exceed a thermal/source vote instead of obeying it. */
    if (!power_ma || input_ma<130 || charge_ma<100 || voltage_mv<4000)
        return BKY_FCP_CHARGE_PLAN_POLICY;

    struct bky_hi6526_field input,charge,voltage,term;
    if (!bky_hi6526_v510_input(input_ma,&r->input_context,&input) ||
        !bky_hi6526_v510_charge(charge_ma,r->battery_mv,r->current_bias_ma,0,&charge) ||
        !bky_hi6526_v510_voltage(voltage_mv,&voltage) ||
        !bky_hi6526_v510_termination(r->terminal_ma,&term))
        return BKY_FCP_CHARGE_PLAN_ENCODING;

    /* Native monitor order: bounded setpoints and termination before CHG_EN.
     * HI6526 V510 silicon forces termination code 3 (400mA) in its setter. */
    struct bky_fcp_charge_plan p={0};
    p.fields[0]=input;
    p.fields[1]=charge;
    p.fields[2]=voltage;
    p.fields[3]=term;
    p.fields[4]=(struct bky_hi6526_field){0x281,0x02,1,0};
    p.fields[5]=(struct bky_hi6526_field){0xf1,0x10,4,1};
    p.count=BKY_FCP_CHARGE_PLAN_FIELDS;
    p.input_limit_ma=input_ma;
    p.charge_limit_ma=charge_ma;
    p.terminal_voltage_mv=voltage_mv;
    p.adapter_power_ma=power_ma;
    p.policy_dpm_mv_unapplied=r->policy->dpm_mv;
    *out=p;
    return BKY_FCP_CHARGE_PLAN_OK;
}
