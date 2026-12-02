/* SPDX-License-Identifier: GPL-2.0-only */
#include "hi6526-adc-codec.h"

static int channel_valid(unsigned channel)
{
    return channel<=6 || channel==8 || (channel>=10 && channel<=13);
}
int bky_hi6526_adc_select(unsigned channel,uint8_t *low,uint8_t *high)
{
    if(!low || !high || !channel_valid(channel))return 0;
    uint8_t l=0,h=0;
    if(channel<8) {
        l=(uint8_t)(1U<<channel);
        if(channel==BKY_ADC_IBUS)h=1; /* native IBUS reference also selected */
    } else h=(uint8_t)(1U<<(channel-8));
    *low=l;*high=h;return 1;
}
int bky_hi6526_adc_ready(uint8_t status)
{
    return !(status&1) && !!(status&0x10);
}
int bky_hi6526_adc_decode(unsigned channel,uint8_t low,uint8_t high,
    int lvc_mode,uint32_t *value)
{
    if(!value || !channel_valid(channel) || (lvc_mode!=0 && lvc_mode!=1))return 0;
    uint32_t v=(uint32_t)low|((uint32_t)(high&0x3f)<<8);
    if(lvc_mode && (channel==BKY_ADC_VBUS || channel==BKY_ADC_VUSB))v=v*4/10+1500;
    *value=v;return 1;
}
int bky_hi6526_v510_chip_temperature(uint32_t raw,int32_t *celsius)
{
    if(!celsius || !raw || raw>0x3fff)return 0;
    int32_t scaled=(int32_t)(2500U*raw/4096);
    *celsius=(14372779-scaled*10000)/34070;return 1;
}
int bky_hi6526_v510_ibat_ma(uint32_t raw,unsigned sense_uohm,uint32_t *ma)
{
    if(!ma || raw>0x3fff || (sense_uohm!=1000 && sense_uohm!=2000 &&
        sense_uohm!=5000 && sense_uohm!=10000))return 0;
    if(sense_uohm==10000)raw/=2;
    if(sense_uohm==1000)raw*=2;
    *ma=raw*10/9;return 1;
}
int bky_hi6526_v510_ibus_ma(uint32_t raw,int direct_mode,unsigned ilimit_code,
    int source_present,uint32_t *ma)
{
    if(!ma || raw>0x3fff || ilimit_code>31 || (direct_mode!=0 && direct_mode!=1) ||
        (source_present!=0 && source_present!=1))return 0;
    if(raw==5333 || !source_present)raw=0;
    if(!direct_mode && ilimit_code<6)raw/=5;
    *ma=direct_mode?raw*5/4:raw*5/8;return 1;
}
