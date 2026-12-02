// SPDX-License-Identifier: GPL-2.0-only
/* Huawei i2c_v400_master.c hs_i2c_speed_config/hs_i2c_init_master, with
 * platform ownership validation before touching the controller. */
#include "i2c-v400-config.h"
int bky_i2c_config_build(uint32_t hz,unsigned mode,uint32_t hold,int restart,
    struct bky_i2c_config *out)
{
    static const uint32_t speed[]={100,400,1000};
    static const uint32_t duty[]={40000/87,6000/19,26000/76};
    struct bky_i2c_config c={0};
    /* Bound all intermediate arithmetic, including the native kHz*ratio. */
    if(!out || hz<1000000 || hz>1000000000 || mode>2 ||
       (restart!=0 && restart!=1))return 0;
    uint32_t khz=hz/1000;
    for(unsigned i=0;i<3;i++) {
        uint32_t cycle=khz/speed[i];
        uint32_t high=cycle*duty[i]/1000;
        c.low[i]=cycle-high;
        c.high[i]=high>8?high-8:1;
        if(!c.low[i])return 0;
    }
    c.hold=hold?hold:1;c.frame=mode|(restart?8U:0);
    *out=c;return 1;
}
enum bky_i2c_result bky_i2c_config_apply(const struct bky_i2c_io *io,
    const struct bky_i2c_config *c)
{
    if(!io || !io->read || !io->write || !c || !c->hold ||
       (c->frame&~11U) || (c->frame&3)>2)return BKY_I2C_ARGUMENT;
    for(unsigned i=0;i<3;i++)if(!c->high[i] || !c->low[i])return BKY_I2C_ARGUMENT;
    uint32_t state=io->read(io->context,0x50),fifo=io->read(io->context,0x2c);
    uint32_t mask=io->read(io->context,0x4c),dma=io->read(io->context,0x34);
    uint32_t ctrl=io->read(io->context,0x28);
    if(state==UINT32_MAX || fifo==UINT32_MAX || mask==UINT32_MAX || dma==UINT32_MAX || ctrl==UINT32_MAX)
        return BKY_I2C_UNAVAILABLE;
    if((state&0x7f)!=0x60 || mask || dma || (fifo&0x208)!=0x208)
        return BKY_I2C_NOT_READY;
    for(unsigned i=0;i<3;i++) {
        io->write(io->context,0x10+i*8,c->high[i]);
        io->write(io->context,0x14+i*8,c->low[i]);
    }
    io->write(io->context,0x30,c->hold);
    io->write(io->context,0,c->frame);
    io->write(io->context,0x28,ctrl|3U);
    io->write(io->context,0x28,ctrl&~3U);
    io->write(io->context,0x28,0xf3c);
    return BKY_I2C_DONE;
}
