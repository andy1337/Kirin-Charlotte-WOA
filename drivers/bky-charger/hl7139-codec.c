/* SPDX-License-Identifier: GPL-2.0-only */
#include "hl7139-codec.h"
#include "hl7139-native.h"
#define H(n) BKY_HL7139_##n
static unsigned bounded(unsigned v,unsigned lo,unsigned hi) {return v<lo?lo:v>hi?hi:v;}
static struct bky_hl7139_field f(unsigned r,unsigned m,unsigned s,unsigned v)
{return (struct bky_hl7139_field){(uint8_t)r,(uint8_t)m,(uint8_t)s,(uint8_t)v};}
int bky_hl7139_encode(enum bky_hl7139_setting setting,uint32_t request,
    enum bky_hl7139_mode mode,struct bky_hl7139_field out[2],size_t *count)
{
    if(!out || !count || (mode!=BKY_HL7139_SC && mode!=BKY_HL7139_LVC))return 0;
    struct bky_hl7139_field a[2];size_t n=1;unsigned value;
    switch(setting) {
    case BKY_HL_VBAT_OVP:
        if(request>20000)return 0;
        value=bounded(request>H(VBAT_OVP_TH_ABOVE_110MV)?request-H(VBAT_OVP_TH_ABOVE_110MV):0,H(VBAT_REG_TH_MIN),H(VBAT_REG_TH_MAX));
        a[0]=f(H(REG_CTRL1_REG),H(REG_CTRL1_VBAT_OVP_TH_MASK),H(REG_CTRL1_VBAT_OVP_TH_SHIFT),3);
        a[1]=f(H(VBAT_REG_REG),H(VBAT_REG_VBAT_REG_TH_MASK),H(VBAT_REG_VBAT_REG_TH_SHIFT),(value-H(VBAT_REG_TH_MIN))/H(VBAT_REG_TH_STEP));n=2;break;
    case BKY_HL_IBAT_OCP:
        if(request>50000)return 0;
        value=bounded(request>H(IBAT_OCP_TH_ABOVE_500MA)?request-H(IBAT_OCP_TH_ABOVE_500MA):0,H(IBAT_REG_TH_MIN),H(IBAT_REG_TH_MAX));
        a[0]=f(H(REG_CTRL1_REG),H(REG_CTRL1_IBAT_OCP_TH_MASK),H(REG_CTRL1_IBAT_OCP_TH_SHIFT),3);
        a[1]=f(H(IBAT_REG_REG),H(IBAT_REG_IBAT_REG_TH_MASK),H(IBAT_REG_IBAT_REG_TH_SHIFT),(value-H(IBAT_REG_TH_MIN))/H(IBAT_REG_TH_STEP));n=2;break;
    case BKY_HL_VBUS_OVP:
        value=bounded(request,H(VBUS_OVP_MIN),H(VBUS_OVP_MAX));
        a[0]=f(H(VBUS_OVP_REG),H(VBUS_OVP_VBUS_OVP_TH_MASK),H(VBUS_OVP_VBUS_OVP_SHIFT),(value-H(VBUS_OVP_MIN))/H(VBUS_OVP_STEP));break;
    case BKY_HL_VGS:
        value=bounded(request,H(VGS_SEL_MIN),H(VGS_SEL_MAX));
        a[0]=f(H(VBUS_OVP_REG),H(VBUS_OVP_VGS_SEL_MASK),H(VBUS_OVP_VGS_SEL_SHIFT),(value-H(VGS_SEL_MIN))/H(VGS_SEL_BASE_STEP));break;
    case BKY_HL_IIN_OCP: {
        if(request>50000)return 0;
        unsigned lo=mode==BKY_HL7139_LVC?H(IIN_REG_TH_BP_MIN):H(IIN_REG_TH_CP_MIN);
        unsigned hi=mode==BKY_HL7139_LVC?H(IIN_REG_TH_BP_MAX):H(IIN_REG_TH_CP_MAX);
        unsigned step=mode==BKY_HL7139_LVC?H(IIN_REG_TH_BP_STEP):H(IIN_REG_TH_CP_STEP);
        value=bounded(request>H(IIN_OCP_TH_ABOVE_250MA)?request-H(IIN_OCP_TH_ABOVE_250MA):0,lo,hi);
        a[0]=f(H(IIN_OC_REG),H(IIN_OC_IIN_OCP_TH_MASK),H(IIN_OC_IIN_OCP_TH_SHIFT),3);
        a[1]=f(H(IIN_REG_REG),H(IIN_REG_IIN_REG_TH_MASK),H(IIN_REG_IIN_REG_TH_SHIFT),(value-lo)/step);n=2;break;
    }
    case BKY_HL_TRACK_OV:
        if(request<H(TRACK_OV_UV_TRACK_OV_MIN))return 0;
        value=bounded(request,H(TRACK_OV_UV_TRACK_OV_MIN),H(TRACK_OV_UV_TRACK_OV_MAX));
        a[0]=f(H(TRACK_OV_UV_REG),H(TRACK_OV_UV_TRACK_OV_MASK),H(TRACK_OV_UV_TRACK_OV_SHIFT),(value-H(TRACK_OV_UV_TRACK_OV_MIN))/H(TRACK_OV_UV_TRACK_OV_STEP));break;
    case BKY_HL_TRACK_UV:
        if(request<H(TRACK_OV_UV_TRACK_UV_MIN))return 0;
        value=bounded(request,H(TRACK_OV_UV_TRACK_UV_MIN),H(TRACK_OV_UV_TRACK_UV_MAX));
        a[0]=f(H(TRACK_OV_UV_REG),H(TRACK_OV_UV_TRACK_UV_MASK),H(TRACK_OV_UV_TRACK_UV_SHIFT),(value-H(TRACK_OV_UV_TRACK_UV_MIN))/H(TRACK_OV_UV_TRACK_UV_STEP));break;
    case BKY_HL_FREQUENCY:
        switch(request) {
        case H(SW_FREQ_500KHZ):value=H(FSW_SET_SW_FREQ_500KHZ);break;
        case H(SW_FREQ_700KHZ):value=H(FSW_SET_SW_FREQ_700KHZ);break;
        case H(SW_FREQ_1100KHZ):value=H(FSW_SET_SW_FREQ_1100KHZ);break;
        case H(SW_FREQ_1300KHZ):value=H(FSW_SET_SW_FREQ_1300KHZ);break;
        case H(SW_FREQ_1600KHZ):value=H(FSW_SET_SW_FREQ_1600KHZ);break;
        default:value=H(FSW_SET_SW_FREQ_900KHZ);break;
        }
        a[0]=f(H(CTRL0_REG),H(CTRL0_FSW_SET_MASK),H(CTRL0_FSW_SET_SHIFT),value);break;
    case BKY_HL_WATCHDOG: {
        const unsigned durations[]={H(WD_TMR_200MS),H(WD_TMR_500MS),H(WD_TMR_1000MS),H(WD_TMR_2000MS),
            H(WD_TMR_5000MS),H(WD_TMR_10000MS),H(WD_TMR_20000MS),H(WD_TMR_40000MS)};
        if(!request) {a[0]=f(H(CTRL2_REG),H(CTRL2_WD_DIS_MASK),H(CTRL2_WD_DIS_SHIFT),1);break;}
        for(value=7;value && request<durations[value];value--) {}
        a[0]=f(H(CTRL2_REG),H(CTRL2_WD_TMR_MASK),H(CTRL2_WD_TMR_SHIFT),value);break;
    }
    default:return 0;
    }
    for(size_t i=0;i<n;i++)out[i]=a[i];*count=n;return 1;
}
int bky_hl7139_identity(uint8_t raw,uint8_t *revision)
{
    if(!revision || (raw&H(DEVICE_ID_DEV_ID_MASK))!=H(DEVICE_ID_HL7139))return 0;
    *revision=(uint8_t)((raw&H(DEVICE_ID_DEV_REV_MASK))>>H(DEVICE_ID_DEV_REV_SHIFT));return 1;
}
static unsigned adc(const uint8_t *v) {return ((unsigned)v[0]<<H(ADC_INVALID_BIT))+(v[1]&H(ADC_GET_VALID_NUM));}
int bky_hl7139_adc_decode(const uint8_t *bytes,size_t count,uint8_t mode,
    uint32_t config,uint32_t actual,struct bky_hl7139_adc *out)
{
    if(!bytes || count!=13 || !out || !config || config>1000 || !actual || actual>1000)return 0;
    unsigned bypass=!!(mode&H(CTRL3_DEV_MODE_MASK));
    struct bky_hl7139_adc d={adc(bytes)*H(ADC_RESOLUTION_4),adc(bytes+2)*(bypass?220U:110U)/100U,
        adc(bytes+4)*125U/100U,(adc(bytes+6)*220U/100U)*config/actual,bytes[12]};
    *out=d;return 1;
}
uint32_t bky_hl7139_faults(uint8_t interrupt,uint8_t a,uint8_t b)
{
    /* All raw bytes remain in the caller's event record. Classified native
     * OVP/OCP/short/thermal/watchdog faults; UCP/track phases need the direct
     * charge supervisor and must not be discarded as an IRQ acknowledgement. */
    return (a&(H(STATUS_A_VBAT_OVP_STS_MASK)|H(STATUS_A_VIN_OVP_STS_MASK))) |
        ((uint32_t)(b&(H(STATUS_B_IBAT_OCP_STS_MASK)|H(STATUS_B_IIN_OCP_STS_MASK)|
            H(STATUS_B_THSD_STS_MASK)|H(STATUS_B_FET_SHORT_STS_MASK)|H(STATUS_B_CFLY_SHORT_STS_MASK)))<<8) |
        ((uint32_t)(interrupt&H(INT_WDOG_I_MASK))<<16);
}
