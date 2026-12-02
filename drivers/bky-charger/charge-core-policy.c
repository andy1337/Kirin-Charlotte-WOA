/* SPDX-License-Identifier: GPL-2.0-only */
/* Huawei charging_core.c voltage, VDPM, segment, inductance and SOH port.
 * Native file-static histories are device-owned. Invalid telemetry clears
 * history and disables the decision; external ceilings are applied last. */
#include "charge-core-policy.h"
static uint32_t minimum(uint32_t a,uint32_t b) {return a<b?a:b;}
static int far(unsigned a,unsigned b) {return a>b?a-b>1:b-a>1;}
void bky_charge_core_reset(struct bky_charge_core_history *h)
{if(h)*h=(struct bky_charge_core_history){0};}
int bky_charge_core_profile_valid(const struct bky_charge_core_profile *p)
{
    if(!p || !bky_charge_profile_valid(&p->temperature) || !p->voltage_count || p->voltage_count>4 ||
       !p->dpm_count || p->dpm_count>5 || !p->segment_count || p->segment_count>3 ||
       !p->inductance_count || p->inductance_count>4 || p->dpm_by_voltage>1 || p->segment_type>2)return 0;
    for(unsigned i=0;i<p->voltage_count;i++) {
        const struct bky_charge_voltage_band *b=&p->voltage[i];
        if(b->min_mv < -32767 || b->max_mv>32767 || b->min_mv>=b->max_mv ||
           (i && b->min_mv!=p->voltage[i-1].max_mv) || b->back_mv<0 || b->back_mv>200 ||
           b->input_ma < -1 || b->input_ma>4000 || b->charge_ma < -1 || b->charge_ma>4000)return 0;
    }
    for(unsigned i=0;i<p->dpm_count;i++) {
        const struct bky_charge_dpm_band *b=&p->dpm[i];
        if(b->min < -32767 || b->max>32767 || b->min>=b->max ||
           (i && b->min<p->dpm[i-1].max) || b->mv<3880 || b->mv>5080 || b->back<0 || b->back>200)return 0;
    }
    for(unsigned i=0;i<p->segment_count;i++) {
        const struct bky_charge_segment_band *b=&p->segment[i];
        if(b->min_mv < -32767 || b->max_mv>32767 || b->min_mv>=b->max_mv ||
           (i && b->min_mv!=p->segment[i-1].max_mv) || b->charge_ma<0 || b->charge_ma>10000 ||
           b->voltage_mv<3500 || (unsigned)b->voltage_mv>p->temperature.maximum.voltage_mv ||
           b->back_mv<0 || b->back_mv>200)return 0;
    }
    for(unsigned i=0;i<p->inductance_count;i++) {
        const struct bky_charge_inductance_band *b=&p->inductance[i];
        if(b->min_soc < -32767 || b->max_soc>32767 || b->min_soc>=b->max_soc ||
           (i && b->min_soc!=p->inductance[i-1].max_soc) || b->input_ma<0 || b->input_ma>5000 ||
           b->back_soc<0 || b->back_soc>5)return 0;
    }
    return 1;
}
static void voltage(const struct bky_charge_core_profile *p,struct bky_charge_core_history *h,
    int32_t mv,struct bky_charge_limits *d)
{
    unsigned i;
    for(i=0;i<p->voltage_count;i++) {
        const struct bky_charge_voltage_band *b=&p->voltage[i];
        if(mv<b->min_mv || mv>=b->max_mv)continue;
        if(!h->voltage_initialized || mv>=h->voltage_mv || b->max_mv-mv>b->back_mv || far(h->voltage_index,i)) {
            d->input_ma=minimum(d->input_ma,b->input_ma<0?p->temperature.maximum.input_ma:(unsigned)b->input_ma);
            d->charge_ma=minimum(d->charge_ma,b->charge_ma<0?p->temperature.maximum.charge_ma:(unsigned)b->charge_ma);
        } else {
            d->input_ma=minimum(d->input_ma,h->voltage_last.input_ma);
            d->charge_ma=minimum(d->charge_ma,h->voltage_last.charge_ma);
        }
        break;
    }
    h->voltage_index=(uint8_t)i;h->voltage_initialized=1;h->voltage_mv=mv;h->voltage_last=*d;
}
static void dpm(const struct bky_charge_core_profile *p,struct bky_charge_core_history *h,int32_t value)
{
    unsigned i;
    for(i=0;i<p->dpm_count;i++) {
        const struct bky_charge_dpm_band *b=&p->dpm[i];
        if(value<b->min || value>=b->max)continue;
        if(!h->dpm_initialized || (value>=h->dpm_value && (!p->dpm_by_voltage || h->dpm_index<=i)) ||
           b->max-value>b->back || far(h->dpm_index,i)) {
            h->dpm_mv=(uint32_t)b->mv;
            if(p->dpm_by_voltage)h->dpm_index=(uint8_t)i;
        }
        break;
    }
    if(!p->dpm_by_voltage)h->dpm_index=(uint8_t)i;
    h->dpm_initialized=1;h->dpm_value=value;
}
static void segment(const struct bky_charge_core_profile *p,struct bky_charge_core_history *h,
    const struct bky_charge_core_reading *r,struct bky_charge_limits *d)
{
    if(!r->high_power) {h->segment_initialized=0;return;}
    if(p->segment_type==2)return;
    unsigned i;
    for(i=0;i<p->segment_count;i++) {
        const struct bky_charge_segment_band *b=&p->segment[i];
        if((int32_t)r->battery_mv<b->min_mv || (int32_t)r->battery_mv>=b->max_mv ||
           (!p->segment_type && r->charging_current_ma>=b->charge_ma))continue;
        if(!p->segment_type && h->segment_initialized && h->segment_index>i &&
           b->max_mv-(int32_t)r->battery_mv<=b->back_mv && !far(h->segment_index,i))i++;
        break;
    }
    if(i==p->segment_count)i=p->segment_type?p->segment_count-1:h->segment_index;
    if(p->segment_type || !h->segment_initialized || h->segment_index==i) {
        d->charge_ma=minimum(d->charge_ma,(uint32_t)p->segment[i].charge_ma);
        d->voltage_mv=minimum(d->voltage_mv,(uint32_t)p->segment[i].voltage_mv);
    } else {
        d->charge_ma=minimum(d->charge_ma,h->segment_last.charge_ma);
        d->voltage_mv=minimum(d->voltage_mv,h->segment_last.voltage_mv);
    }
    h->segment_index=(uint8_t)i;h->segment_flag=(uint8_t)i;h->segment_initialized=1;h->segment_last=*d;
}
static void inductance(const struct bky_charge_core_profile *p,struct bky_charge_core_history *h,
    const struct bky_charge_core_reading *r,struct bky_charge_limits *d)
{
    if(!r->high_power)return;
    unsigned i;
    for(i=0;i<p->inductance_count;i++) {
        const struct bky_charge_inductance_band *b=&p->inductance[i];
        if((int32_t)r->soc<b->min_soc || (int32_t)r->soc>=b->max_soc)continue;
        if(!h->inductance_initialized || h->inductance_index<=i ||
           b->max_soc-(int32_t)r->soc>b->back_soc || far(h->inductance_index,i))
            d->input_ma=minimum(d->input_ma,(uint32_t)b->input_ma);
        else d->input_ma=minimum(d->input_ma,h->inductance_ma);
        break;
    }
    h->inductance_index=(uint8_t)i;h->inductance_initialized=1;h->inductance_ma=d->input_ma;
}
int bky_charge_core_step(const struct bky_charge_core_profile *p,struct bky_charge_core_history *h,
    const struct bky_charge_core_reading *r,const struct bky_charge_limits *ceilings,struct bky_charge_core_decision *out)
{
    if(!h || !r || !ceilings || !out || !bky_charge_core_profile_valid(p))return 0;
    struct bky_charge_core_decision d={0};
    if(!r->valid || r->battery_mv<2500 || r->battery_mv>4700 || r->soc>100 ||
       r->charging_current_ma < -20000 || r->charging_current_ma>20000 || r->design_fcc_mah>50000 ||
       !ceilings->input_ma || !ceilings->charge_ma || !ceilings->voltage_mv) {
        bky_charge_core_reset(h);*out=d;return 1;
    }
    if(!bky_charge_policy_step(&p->temperature,&h->temperature,1,r->temperature_c,r->battery_mv,
        &p->temperature.maximum,&d.charge))return 0;
    voltage(p,h,(int32_t)r->battery_mv,&d.charge.limit);
    dpm(p,h,p->dpm_by_voltage?(int32_t)r->battery_mv:(int32_t)r->soc);
    segment(p,h,r,&d.charge.limit);inductance(p,h,r,&d.charge.limit);
    if(r->soh_voltage_mv)d.charge.limit.voltage_mv=minimum(d.charge.limit.voltage_mv,r->soh_voltage_mv);
    if(r->soh_current_ma)d.charge.limit.charge_ma=minimum(d.charge.limit.charge_ma,r->soh_current_ma);
    /* Native coul_drv MAX_BATT_CHARGE_CUR_RATIO=70, BASP_PARA_SCALE=100. */
    if(h->segment_flag && r->design_fcc_mah)
        d.charge.limit.charge_ma=minimum(d.charge.limit.charge_ma,r->design_fcc_mah*70U/100U);
    d.charge.limit.input_ma=minimum(d.charge.limit.input_ma,ceilings->input_ma);
    d.charge.limit.charge_ma=minimum(d.charge.limit.charge_ma,ceilings->charge_ma);
    d.charge.limit.voltage_mv=minimum(d.charge.limit.voltage_mv,ceilings->voltage_mv);
    d.dpm_mv=h->dpm_mv;d.segment=h->segment_flag;
    d.charge.enabled=d.charge.limit.input_ma && d.charge.limit.charge_ma && d.charge.limit.voltage_mv && d.dpm_mv;
    *out=d;return 1;
}
