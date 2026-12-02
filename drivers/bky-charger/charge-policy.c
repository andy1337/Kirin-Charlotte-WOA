/* SPDX-License-Identifier: GPL-2.0-only */
/* Temperature/hysteresis port of Huawei charging_core.c:
 * charge_core_tbatt_handler and charge_core_overheat_protect.
 * Native static state becomes explicit per-device state. Invalid-input handling
 * and final external ceilings are additions; no policy is applied to hardware. */
#include "charge-policy.h"

static uint32_t smaller(uint32_t a,uint32_t b) {return a<b?a:b;}
void bky_charge_policy_reset(struct bky_charge_history *h)
{
    if(h)*h=(struct bky_charge_history){0};
}
int bky_charge_profile_valid(const struct bky_charge_profile *p)
{
    if(!p || !p->maximum.input_ma || p->maximum.input_ma>4000 ||
        !p->maximum.charge_ma || p->maximum.charge_ma>4000 ||
        p->maximum.voltage_mv<3500 || p->maximum.voltage_mv>4500 ||
        p->high_temp_limit>1)return 0;
    for(unsigned i=0;i<BKY_CHARGE_TEMP_BANDS;i++) {
        const struct bky_charge_band *b=&p->band[i];
        if(b->min_c < -32767 || b->max_c>32767 || b->min_c>=b->max_c ||
            (i && b->min_c!=p->band[i-1].max_c) ||
            b->input_ma < -1 || b->input_ma>4000 ||
            b->charge_ma < -1 || b->charge_ma>4000 ||
            b->voltage_mv<3500 || (uint32_t)b->voltage_mv>p->maximum.voltage_mv ||
            b->back_c<0 || b->back_c>5)return 0;
    }
    return 1;
}
int bky_charge_policy_step(const struct bky_charge_profile *p,
    struct bky_charge_history *h,int valid,int32_t temp,uint32_t mv,
    const struct bky_charge_limits *ceilings,struct bky_charge_decision *out)
{
    if(!p || !h || !ceilings || !out || !bky_charge_profile_valid(p))return 0;
    struct bky_charge_decision d={0};
    unsigned i;
    for(i=0;i<BKY_CHARGE_TEMP_BANDS;i++)
        if(temp>=p->band[i].min_c && temp<p->band[i].max_c)break;
    if(!valid || mv<2500 || mv>4700 || i==BKY_CHARGE_TEMP_BANDS ||
        !ceilings->input_ma || !ceilings->charge_ma || !ceilings->voltage_mv) {
        bky_charge_policy_reset(h);*out=d;return 1;
    }
    const struct bky_charge_band *b=&p->band[i];
    int distance=(int)h->previous_band-(int)i;
    if(!h->initialized || temp>=h->previous_c || b->max_c-temp>b->back_c ||
        distance>1 || distance < -1) {
        h->previous.input_ma=b->input_ma==-1?p->maximum.input_ma:(uint32_t)b->input_ma;
        h->previous.charge_ma=b->charge_ma==-1?p->maximum.charge_ma:(uint32_t)b->charge_ma;
        h->previous.voltage_mv=(uint32_t)b->voltage_mv;
        h->warm=p->high_temp_limit && b->voltage_mv==p->band[BKY_CHARGE_TEMP_BANDS-1].voltage_mv;
    }
    h->previous_c=temp;h->previous_band=(uint8_t)i;h->initialized=1;
    d.limit=h->previous;d.band=(uint8_t)i;d.warm=h->warm;
    if(p->high_temp_limit) {
        const struct bky_charge_band *hot=&p->band[BKY_CHARGE_TEMP_BANDS-1];
        if(temp>=hot->min_c) {
            /* Saturation avoids the native static int counter overflowing
             * during a long high-temperature, below-threshold interval. */
            if(h->overheat_count<2)h->overheat_count++;
            if(mv>(uint32_t)hot->voltage_mv && h->overheat_count>=2) {
                d.limit.input_ma=100;d.overheated=1;
            }
        } else h->overheat_count=0;
    }
    d.limit.input_ma=smaller(d.limit.input_ma,smaller(ceilings->input_ma,p->maximum.input_ma));
    d.limit.charge_ma=smaller(d.limit.charge_ma,smaller(ceilings->charge_ma,p->maximum.charge_ma));
    d.limit.voltage_mv=smaller(d.limit.voltage_mv,smaller(ceilings->voltage_mv,p->maximum.voltage_mv));
    d.enabled=d.limit.input_ma && d.limit.charge_ma && d.limit.voltage_mv;
    *out=d;return 1;
}
