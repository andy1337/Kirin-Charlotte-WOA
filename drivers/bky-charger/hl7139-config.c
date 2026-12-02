/* SPDX-License-Identifier: GPL-2.0-only */
/* Native hl7139_reg_init and lvc/sc_opt_regs, checked field recipes only. */
#include "hl7139-config.h"
#include "hl7139-native.h"
#define H(n) BKY_HL7139_##n
static int append(struct bky_hl7139_config *p,unsigned reg,unsigned mask,unsigned shift,unsigned value)
{
    if(p->count>=BKY_HL7139_MAX_FIELDS || !mask || mask>255 || shift>7 || (value<<shift)>255 ||
       ((value<<shift)&~mask))return 0;
    p->field[p->count++]=(struct bky_hl7139_field){(uint8_t)reg,(uint8_t)mask,(uint8_t)shift,(uint8_t)value};return 1;
}
static int setting(struct bky_hl7139_config *p,enum bky_hl7139_setting key,unsigned value)
{
    struct bky_hl7139_field f[2];size_t n;
    if(!bky_hl7139_encode(key,value,(enum bky_hl7139_mode)p->mode,f,&n))return 0;
    for(size_t i=0;i<n;i++)if(!append(p,f[i].reg,f[i].mask,f[i].shift,f[i].value))return 0;
    return 1;
}
int bky_hl7139_config_build(const struct bky_hl7139_board *b,uint8_t revision,
    enum bky_hl7139_mode mode,struct bky_hl7139_config *out)
{
    if(!b || !out || b->slave!=0x5f || b->role!=1 || !b->sense_actual || b->sense_actual>1000 ||
       !b->sense_config || b->sense_config>1000 || !b->watchdog_ms || b->watchdog_ms>40000 ||
       !b->sc_input_ocp_ma || b->sc_input_ocp_ma>5000 || !b->sc_battery_ocp_ma || b->sc_battery_ocp_ma>10000 ||
       b->battery_ovp_mv<4100 || b->battery_ovp_mv>4710 || b->poll_irq>1 || revision>15 ||
       (mode!=BKY_HL7139_SC && mode!=BKY_HL7139_LVC))return 0;
    struct bky_hl7139_config p={.mode=(uint8_t)mode,.watchdog_ms=b->watchdog_ms,.watchdog_disabled=!revision};
    /* Advertise the encoded deadline, not the caller's unquantized request.
     * The real board is exactly1000ms. A1500ms request selects1000ms hardware. */
    if(revision) {
        static const uint32_t deadlines[]={200,500,1000,2000,5000,10000,20000,40000};
        struct bky_hl7139_field f[2];size_t count;
        if(!bky_hl7139_encode(BKY_HL_WATCHDOG,b->watchdog_ms,mode,f,&count) || count!=1)return 0;
        p.watchdog_ms=deadlines[f[0].value];
    }
    /* Verified OFF is also required by the executor before these fields. */
    if(!append(&p,H(CTRL0_REG),H(CTRL0_CHG_EN_MASK),H(CTRL0_CHG_EN_SHIFT),H(CTRL0_CHG_OFF)))return 0;
    if(revision && !setting(&p,BKY_HL_WATCHDOG,b->watchdog_ms))return 0;
    if(!append(&p,H(CTRL2_REG),H(CTRL2_WD_DIS_MASK),H(CTRL2_WD_DIS_SHIFT),!revision) ||
       !setting(&p,BKY_HL_TRACK_OV,H(TRACK_OV_UV_TRACK_OV_MIN)) ||
       !setting(&p,BKY_HL_TRACK_UV,H(TRACK_OV_UV_TRACK_UV_MAX)) ||
       !setting(&p,BKY_HL_VGS,H(VGS_SEL_INIT)) || !setting(&p,BKY_HL_VBUS_OVP,H(VBUS_OVP_INIT)) ||
       !setting(&p,BKY_HL_FREQUENCY,b->frequency_khz) || !setting(&p,BKY_HL_VBAT_OVP,H(VBAT_OVP_INIT)) ||
       !setting(&p,BKY_HL_IBAT_OCP,H(IBAT_OCP_INIT)))return 0;
    /* Native common initialization is BYPASS even when the final mode is SC. */
    uint8_t final_mode=p.mode;p.mode=BKY_HL7139_LVC;
    if(!setting(&p,BKY_HL_IIN_OCP,H(IIN_OCP_BP_INIT)))return 0;
    p.mode=final_mode;
    if(!append(&p,H(ADC_CTRL0_REG),H(ADC_CTRL0_ADC_READ_EN_MASK),H(ADC_CTRL0_ADC_READ_EN_SHIFT),1) ||
       !append(&p,H(VBUS_OVP_REG),H(VBUS_OVP_VBUS_PD_EN_MASK),H(VBUS_OVP_VBUS_PD_EN_SHIFT),1) ||
       !append(&p,H(REG_CTRL1_REG),H(REG_CTRL1_VBAT_REG_DIS_MASK),H(REG_CTRL1_VBAT_REG_DIS_SHIFT),1) ||
       !append(&p,H(REG_CTRL1_REG),H(REG_CTRL1_IBAT_REG_DIS_MASK),H(REG_CTRL1_IBAT_REG_DIS_SHIFT),1) ||
       !append(&p,H(REG_CTRL0_REG),H(REG_CTRL0_IIN_REG_DIS_MASK),H(REG_CTRL0_IIN_REG_DIS_SHIFT),1) ||
       !append(&p,H(INT_MSK_REG),255,0,255))return 0;
    /* Native default DT close_ibat_ocp=0: retain all hardware OVP/OCP bits.
     * Turning off closed-loop regulation above is not disabling protection. */
    if(!setting(&p,BKY_HL_TRACK_OV,H(TRACK_OV_UV_TRACK_OV_MAX)) ||
       !setting(&p,BKY_HL_TRACK_UV,mode==BKY_HL7139_LVC?H(TRACK_OV_UV_TRACK_UV_MIN):H(TRACK_OV_UV_TRACK_UV_INIT)) ||
       !setting(&p,BKY_HL_VGS,H(VGS_SEL_INIT)) || !setting(&p,BKY_HL_VBUS_OVP,H(VBUS_OVP_INIT)) ||
       !setting(&p,BKY_HL_VBAT_OVP,mode==BKY_HL7139_LVC?H(VBAT_OVP_INIT):b->battery_ovp_mv) ||
       !setting(&p,BKY_HL_IBAT_OCP,mode==BKY_HL7139_LVC?H(IBAT_OCP_INIT):b->sc_battery_ocp_ma) ||
       !setting(&p,BKY_HL_IIN_OCP,mode==BKY_HL7139_LVC?H(IIN_OCP_BP_INIT):b->sc_input_ocp_ma) ||
       !append(&p,H(CTRL3_REG),H(CTRL3_DEV_MODE_MASK),H(CTRL3_DEV_MODE_SHIFT),mode==BKY_HL7139_LVC?H(CTRL3_BPMODE):H(CTRL3_CPMODE)))return 0;
    *out=p;return 1;
}
uint8_t bky_hl7139_write_mask(uint8_t r)
{
    switch(r) {
    case H(INT_MSK_REG):return 255;
    case H(VBAT_REG_REG):return H(VBAT_REG_VBAT_REG_TH_MASK);
    case H(IBAT_REG_REG):return H(IBAT_REG_IBAT_REG_TH_MASK);
    case H(VBUS_OVP_REG):return H(VBUS_OVP_VBUS_PD_EN_MASK)|H(VBUS_OVP_VGS_SEL_MASK)|H(VBUS_OVP_VBUS_OVP_TH_MASK);
    case H(IIN_REG_REG):return H(IIN_REG_IIN_REG_TH_MASK);
    case H(IIN_OC_REG):return H(IIN_OC_IIN_OCP_TH_MASK);
    case H(REG_CTRL0_REG):return H(REG_CTRL0_IIN_REG_DIS_MASK);
    case H(REG_CTRL1_REG):return H(REG_CTRL1_VBAT_REG_DIS_MASK)|H(REG_CTRL1_IBAT_REG_DIS_MASK)|H(REG_CTRL1_VBAT_OVP_TH_MASK)|H(REG_CTRL1_IBAT_OCP_TH_MASK);
    case H(CTRL0_REG):return H(CTRL0_CHG_EN_MASK)|H(CTRL0_FSW_SET_MASK);
    case H(CTRL2_REG):return H(CTRL2_WD_DIS_MASK)|H(CTRL2_WD_TMR_MASK);
    case H(CTRL3_REG):return H(CTRL3_DEV_MODE_MASK);
    case H(TRACK_OV_UV_REG):return H(TRACK_OV_UV_TRACK_OV_MASK)|H(TRACK_OV_UV_TRACK_UV_MASK);
    case H(ADC_CTRL0_REG):return H(ADC_CTRL0_ADC_READ_EN_MASK);
    default:return 0;
    }
}
int bky_hl7139_read_allowed(uint8_t r)
{
    return (r<=H(TS_TH_REG) && r!=H(INT_REG) && r!=H(STATUS_A_REG) && r!=H(STATUS_B_REG)) ||
        (r>=H(ADC_CTRL0_REG) && r<=H(ADC_TDIE_1_REG));
}
