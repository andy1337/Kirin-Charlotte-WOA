// SPDX-License-Identifier: GPL-2.0-only
/* Huawei i2c_v400_master.c:hs_i2c_xfer_msg and schargerV600 __switch_page.
 * Native command bits: read8, STOP9, repeated START10. */
#include "hi6526-i2c-plan.h"
#include "hi6526-registers.h"
#include "charge-access.h"
#include "ufcs-chip-native.h"
int bky_hi6526_i2c_read_plan(uint16_t reg,size_t bytes,
    struct bky_hi6526_i2c_plan *out)
{
    struct bky_hi6526_i2c_plan p={0};size_t allowed=0;
    if(!out)return 0;
    switch(reg) {
    case 0x2c9:allowed=4;break;
    case 0x2cd:allowed=2;break;
    case 0x2ea:case 0x1d9:case 0x1e0:case 0xf4:case 0xf1:
    case 0x282:case 0x28a:case 0x28b:allowed=1;break;
    default:return 0;
    }
    if(bytes!=allowed)return 0;
    p.slave=0x6b;p.receive_bytes=(uint8_t)bytes;
    p.page_select[0]=0x7f;p.page_select[1]=(uint16_t)((reg>>8)|0x200);
    p.read[0]=reg&0xff;
    for(size_t i=0;i<bytes;i++)
        p.read[i+1]=(uint16_t)(0x100|(i==0?0x400:0)|(i==bytes-1?0x200:0));
    p.read_commands=(uint8_t)(bytes+1);
    *out=p;return 1;
}
int bky_hi6526_i2c_adc_plan(uint16_t reg,int write,uint8_t value,
    struct bky_hi6526_i2c_plan *out)
{
    struct bky_hi6526_i2c_plan p={0};int allowed=0;
    if(!out || (write!=0 && write!=1))return 0;
    if(write) {
        allowed=reg>=BKY_HI6526_ADC_CTRL0 && reg<=BKY_HI6526_ADC_LOW;
        if(reg==BKY_HI6526_ADC_CTRL0 && value!=0 && value!=0x10 && value!=0x80 && value!=0x90)
            allowed=0;
    } else {
        allowed=(reg>=BKY_HI6526_ADC_CTRL0 && reg<=BKY_HI6526_ADC_LOW) ||
            reg==BKY_HI6526_ADC_STATUS || reg==BKY_HI6526_SC_MODE || reg==BKY_HI6526_LVC_MODE;
        /* Valid native ADC channels: 0..6, 8, 10..13, low/high bytes. */
        if(reg>=BKY_HI6526_ADC_DATA && reg<=BKY_HI6526_ADC_DATA+27) {
            unsigned channel=(reg-BKY_HI6526_ADC_DATA)/2;
            if(channel!=7 && channel!=9)allowed=1;
        }
    }
    if(!allowed)return 0;
    p.slave=0x6b;p.page_select[0]=0x7f;
    p.page_select[1]=(uint16_t)((reg>>8)|0x200);
    p.read[0]=reg&0xff;
    p.read[1]=write?(uint16_t)(value|0x200):0x700;
    p.read_commands=2;p.receive_bytes=(uint8_t)!write;
    *out=p;return 1;
}

int bky_hi6526_i2c_charge_plan(uint16_t reg,int write,uint8_t value,
    struct bky_hi6526_i2c_plan *out)
{
    struct bky_hi6526_i2c_plan p={0};
    if(!out || (write!=0 && write!=1) ||
       !(write?!!bky_charge_write_mask(reg):bky_charge_read_allowed(reg)))return 0;
    p.slave=0x6b;p.page_select[0]=0x7f;
    p.page_select[1]=(uint16_t)((reg>>8)|0x200);
    p.read[0]=reg&0xff;p.read[1]=write?(uint16_t)(value|0x200):0x700;
    p.read_commands=2;p.receive_bytes=(uint8_t)!write;*out=p;return 1;
}
static int protocol_register(enum bky_hi6526_protocol_engine engine,unsigned reg,int write)
{
    if(engine==BKY_HI6526_ACCP_ENGINE) {
        if(reg==0x81 || reg==0x84 || reg==0x85 || reg==0x87 || reg==0x99 || reg==0x9a || reg==0x9f ||
            (reg>=0x88 && reg<=0x8f))return 1;
        return !write && (reg==0x80 || reg==0xa1 || reg==0x180 || reg==0x181 || (reg>=0x90 && reg<=0x97));
    }
    if(engine==BKY_HI6526_UFCS_ENGINE) {
        if(reg==0x9f || reg==0x380 || reg==0x381 || reg==0x383 || reg==0x394 || reg==0x395 || reg==0x397 ||
            reg==0x398 || reg==0x39b || reg==0x39c || reg==0x39e || reg==0x39f || reg==0x3a1 ||
            reg==0x3a7 || reg==0x3a8 || reg==0x3a9 || reg==0x3aa || reg==0x3b5 || reg==0x3bf ||
            (reg>=0x3c0 && reg<=0x3ff))return 1;
        return !write && (reg==0x81 || reg==BKY_UFCS_CHIP_reg_irq_vusb_uv_flag ||
            reg==0x3a6 || reg==0x3ae || reg==0x6bf || (reg>=0x6c0 && reg<=0x6ff));
    }
    if(engine==BKY_HI6526_TCPC_ENGINE) {
        if(reg==0x10 || reg==0x11 || reg==0x2e || reg==0x2f || (reg>=0x50 && reg<=0x6f))return 1;
        return !write && ((reg>=0x12 && reg<=0x1f) || (reg>=0x30 && reg<=0x4f));
    }
    return 0;
}
int bky_hi6526_i2c_protocol_plan(enum bky_hi6526_protocol_engine engine,
    uint16_t reg,int write,const uint8_t *values,size_t bytes,struct bky_hi6526_i2c_plan *out)
{
    if(!out || (write!=0 && write!=1) || !bytes || bytes>32 || (write && !values) ||
       bytes>256-(reg&255U))return 0;
    for(size_t i=0;i<bytes;i++)if(!protocol_register(engine,reg+(unsigned)i,write))return 0;
    struct bky_hi6526_i2c_plan p={0};p.slave=0x6b;p.page_select[0]=0x7f;
    p.page_select[1]=(uint16_t)((reg>>8)|0x200);p.read[0]=reg&0xff;
    for(size_t i=0;i<bytes;i++)p.read[i+1]=(uint16_t)((write?values[i]:(0x100|(i==0?0x400:0)))|(i==bytes-1?0x200:0));
    p.read_commands=(uint8_t)(bytes+1);p.receive_bytes=write?0:(uint8_t)bytes;*out=p;return 1;
}
