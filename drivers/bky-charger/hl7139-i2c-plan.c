/* SPDX-License-Identifier: GPL-2.0-only */
#include "hl7139-i2c-plan.h"
#include "hl7139-config.h"
static int build(uint8_t reg,int write,uint8_t value,size_t bytes,
    struct bky_hi6526_i2c_plan *out)
{
    struct bky_hi6526_i2c_plan p={.slave=0x5f};
    p.read[0]=reg;
    if(write) {p.read[1]=(uint16_t)(0x200U|value);p.read_commands=2;}
    else {
        p.receive_bytes=(uint8_t)bytes;p.read_commands=(uint8_t)(bytes+1);
        for(size_t i=0;i<bytes;i++)p.read[i+1]=(uint16_t)(0x100U|(!i?0x400U:0U)|(i+1==bytes?0x200U:0U));
    }
    *out=p;return 1;
}
int bky_hl7139_i2c_plan(uint8_t reg,int write,uint8_t value,size_t bytes,
    struct bky_hi6526_i2c_plan *out)
{
    if(!out || (write!=0 && write!=1) || !bytes || bytes>32 || (size_t)reg+bytes>256)return 0;
    if(write) {
        if(bytes!=1 || !bky_hl7139_write_mask(reg))return 0;
    } else {
        for(size_t i=0;i<bytes;i++)if(!bky_hl7139_read_allowed((uint8_t)(reg+i)))return 0;
    }
    return build(reg,write,value,bytes,out);
}
int bky_hl7139_event_plan(uint8_t reg,struct bky_hi6526_i2c_plan *out)
{
    if(!out || (reg!=1 && reg!=5 && reg!=6))return 0;
    return build(reg,0,0,1,out);
}
