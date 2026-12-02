/* SPDX-License-Identifier: GPL-2.0-only */
/* Board DT pinctrl-v500 and clk-char-cs.c clock tree/gate port. */
#include "i2c6-platform.h"
static const unsigned bank[6]={2,2,3,3,3,3};
static const unsigned offset[6]={0x10,0x14,0x10,0x14,0x810,0x814};
int bky_i2c6_clock_hz(uint32_t mux,uint32_t div,uint32_t gate,uint32_t *hz)
{
    if(!hz || mux==UINT32_MAX || div==UINT32_MAX || gate==UINT32_MAX)return 0;
    if(!(mux&0x2000U))*hz=19200000;
    else {
        if(!(gate&0x400U))return 0;
        *hz=(1671168000U/5U)/(((div>>4)&15U)+1U);
    }
    return 1;
}
static int valid(const struct bky_i2c6_platform_io *io)
{return io && io->read && io->write && io->delay_us;}
int bky_i2c6_reset_idle(const struct bky_i2c6_platform_io *io,
    const struct bky_i2c6_platform_state *s)
{
    const uint32_t bit=1U<<19;
    if(!valid(io) || !s || !s->attached)return 0;
    uint32_t gate=io->read(io->context,1,0x18),reset=io->read(io->context,1,0x68);
    uint32_t state=io->read(io->context,0,0x50),fifo=io->read(io->context,0,0x2c);
    uint32_t mask=io->read(io->context,0,0x4c),dma=io->read(io->context,0,0x34);
    if(gate==UINT32_MAX || reset==UINT32_MAX || state==UINT32_MAX ||
       fifo==UINT32_MAX || mask==UINT32_MAX || dma==UINT32_MAX ||
       !(gate&0x40000000U) || (reset&bit) || (state&0x7f)!=0x60 ||
       (fifo&0x208)!=0x208 || mask || dma)return 0;
    io->write(io->context,1,0x60,bit);
    unsigned asserted=0;
    for(unsigned i=0;i<10;i++) {
        uint32_t now=io->read(io->context,1,0x68);
        io->delay_us(io->context,1);
        if(now==UINT32_MAX)break;
        if(now&bit) {asserted=1;break;}
    }
    /* Always release only our bit, including a failed assertion readback. */
    io->write(io->context,1,0x64,bit);
    for(unsigned i=0;i<10;i++) {
        uint32_t now=io->read(io->context,1,0x68);
        io->delay_us(io->context,1);
        if(now==UINT32_MAX)return 0;
        if(!(now&bit)) {
            /* Native probe/resume masks IRQs after initializing its own
             * freshly reset controller. Real BKY resets INT_MASK to1.
             * This value is not a foreign owner: ownership was checked
             * before asserting our reset. Mask/clear even if the assertion
             * readback failed, once deassertion is confirmed, so a failed
             * D0 entry never gates a live default interrupt source. */
            io->write(io->context,0,0x4c,0);
            io->write(io->context,0,0x48,0xffff);
            return (int)asserted;
        }
    }
    return 0;
}
void bky_i2c6_detach(const struct bky_i2c6_platform_io *io,struct bky_i2c6_platform_state *s)
{
    if(!valid(io) || !s)return;
    for(unsigned i=6;i>0;i--)if((s->changed&(1U<<(i-1))) &&
        io->read(io->context,bank[i-1],offset[i-1])==s->current[i-1])
        io->write(io->context,bank[i-1],offset[i-1],s->saved[i-1]);
    if(s->gate_added)io->write(io->context,1,0x14,0x40000000U);
    *s=(struct bky_i2c6_platform_state){0};
}
enum bky_i2c6_attach_result bky_i2c6_attach(const struct bky_i2c6_platform_io *io,
    struct bky_i2c6_platform_state *s)
{
    if(!valid(io) || !s || s->attached || s->changed || s->gate_added)return BKY_I2C6_ARGUMENT;
    uint32_t gate=io->read(io->context,1,0x18),reset=io->read(io->context,1,0x68);
    uint32_t mux=io->read(io->context,1,0xac),div=io->read(io->context,1,0xe8);
    uint32_t parent=io->read(io->context,1,0xf8),hz;
    if(gate==UINT32_MAX || reset==UINT32_MAX || mux==UINT32_MAX ||
       div==UINT32_MAX || parent==UINT32_MAX)return BKY_I2C6_UNAVAILABLE;
    if(reset&(1U<<19))return BKY_I2C6_RESET_ACTIVE;
    if(!bky_i2c6_clock_hz(mux,div,parent,&hz))return BKY_I2C6_PARENT_GATED;
    for(unsigned i=0;i<6;i++) {
        s->saved[i]=io->read(io->context,bank[i],offset[i]);
        if(s->saved[i]==UINT32_MAX)return BKY_I2C6_UNAVAILABLE;
        s->current[i]=i<4?(s->saved[i]&~7U)|1U:(s->saved[i]&~0x73U)|0x20U;
    }
    s->clock_hz=hz;
    /* All observations validated before first write; no shared mux/divider
     * or reset manipulation. EN/DIS are write-one, not RMW registers. */
    for(unsigned i=0;i<6;i++)if(s->saved[i]!=s->current[i]) {
        s->changed|=1U<<i;
        io->write(io->context,bank[i],offset[i],s->current[i]);
        if(io->read(io->context,bank[i],offset[i])!=s->current[i])goto failed;
    }
    if(!(gate&0x40000000U)) {
        s->gate_added=1;io->write(io->context,1,0x10,0x40000000U);
        unsigned i;
        for(i=0;i<100;i++) {
            uint32_t now=io->read(io->context,1,0x18);
            if(now==UINT32_MAX)goto failed;
            if(now&0x40000000U)break;
            io->delay_us(io->context,10);
        }
        if(i==100)goto failed;
    }
    s->attached=1;return BKY_I2C6_ATTACHED;
failed:
    bky_i2c6_detach(io,s);return BKY_I2C6_READBACK_FAILED;
}
