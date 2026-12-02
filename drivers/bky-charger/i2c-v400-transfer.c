/* SPDX-License-Identifier: GPL-2.0-only */
/* Huawei i2c_v400_master.c: prepare_xfer, xfer_init, fifo_clear, xfer_msg,
 * read and read_clear_intrbits. Fixed telemetry and separate ADC plans.
 * Both phases use a complete STOP-delimited transfer. */
#include "i2c-v400-transfer.h"
#define FRAME 0x00U
#define ADDRESS 0x04U
#define COMMAND 0x08U
#define RECEIVE 0x0cU
#define FIFO_CONTROL 0x28U
#define FIFO_STATE 0x2cU
#define DMA_CONTROL 0x34U
#define IRQ_STATUS 0x44U
#define IRQ_CLEAR 0x48U
#define IRQ_MASK 0x4cU
#define STATE 0x50U
#define ERROR_SOURCE 0x54U
#define IRQ_DONE 1U
#define IRQ_ERROR 2U
#define IRQ_FIFO_ERROR 4U
#define IRQ_RX 8U
#define TX_EMPTY (1U<<9)
#define TX_FULL (1U<<11)
#define RX_EMPTY (1U<<3)
static uint32_t rd(struct bky_i2c_transfer*t,uint32_t o){return t->io.read(t->io.context,o);}
static void wr(struct bky_i2c_transfer*t,uint32_t o,uint32_t n){t->io.write(t->io.context,o,n);}
static enum bky_i2c_result fail(struct bky_i2c_transfer*t,enum bky_i2c_result r)
{
    if(t->owned)wr(t,IRQ_MASK,0);
    t->faulted=1;t->result=r;return r;
}
int bky_i2c_transfer_init(struct bky_i2c_transfer*t,const struct bky_i2c_io*io)
{
    if(!t || !io || !io->read || !io->write)return 0;
    *t=(struct bky_i2c_transfer){.io=*io};return 1;
}
static enum bky_i2c_result begin_phase(struct bky_i2c_transfer*t)
{
    const uint16_t *commands=t->phase?t->plan.read:t->plan.page_select;
    unsigned count=t->phase?t->plan.read_commands:2;
    uint32_t state=rd(t,STATE),fifo=rd(t,FIFO_STATE),frame=rd(t,FRAME);
    if(state==UINT32_MAX || fifo==UINT32_MAX || frame==UINT32_MAX)
        return fail(t,BKY_I2C_UNAVAILABLE);
    if((state&0x7f)!=0x60 || !(fifo&TX_EMPTY) || !(fifo&RX_EMPTY) ||
        (fifo&TX_FULL) || rd(t,DMA_CONTROL) || rd(t,IRQ_MASK))
        return fail(t,BKY_I2C_NOT_READY);
    /* No active owner; caller holds the platform bus lock. Preserve timing,
     * speed and hold registers. Native 7-bit + repeated START configuration. */
    uint32_t control=rd(t,FIFO_CONTROL);
    if(control==UINT32_MAX)return fail(t,BKY_I2C_UNAVAILABLE);
    t->owned=1;
    wr(t,FRAME,(frame&~4U)|8U);wr(t,ADDRESS,t->plan.slave);
    wr(t,FIFO_CONTROL,control|3U);wr(t,FIFO_CONTROL,control&~3U);
    wr(t,IRQ_CLEAR,0xffff);
    /* Native xfer_init enables completion/error/RX before xfer_msg queues
     * commands. The caller's IRQ lock prevents an ISR observing half a phase. */
    t->result=BKY_I2C_PENDING;
    wr(t,IRQ_MASK,IRQ_DONE|IRQ_ERROR|IRQ_RX);
    /* Each phase has at most33 FIFO commands, below the native depth64. */
    for(unsigned i=0;i<count;i++)wr(t,COMMAND,commands[i]);
    return t->result;
}
static enum bky_i2c_result start_plan(struct bky_i2c_transfer*t,
    const struct bky_hi6526_i2c_plan *plan,int paged)
{
    if(t->faulted || t->result==BKY_I2C_PENDING)return BKY_I2C_NOT_READY;
    t->plan=*plan;t->phase=(uint8_t)!paged;t->received=0;t->error_source=0;t->owned=0;
    return begin_phase(t);
}
enum bky_i2c_result bky_i2c_transfer_start(struct bky_i2c_transfer*t,uint16_t reg,size_t bytes)
{
    struct bky_hi6526_i2c_plan plan;
    if(!t || !t->io.read || !t->io.write || !bky_hi6526_i2c_read_plan(reg,bytes,&plan))return BKY_I2C_ARGUMENT;
    return start_plan(t,&plan,1);
}
enum bky_i2c_result bky_i2c_transfer_adc_start(struct bky_i2c_transfer*t,uint16_t reg,int write,uint8_t value)
{
    struct bky_hi6526_i2c_plan plan;
    if(!t || !t->io.read || !t->io.write || !bky_hi6526_i2c_adc_plan(reg,write,value,&plan))return BKY_I2C_ARGUMENT;
    return start_plan(t,&plan,1);
}
enum bky_i2c_result bky_i2c_transfer_charge_start(struct bky_i2c_transfer*t,uint16_t reg,int write,uint8_t value)
{
    struct bky_hi6526_i2c_plan plan;
    if(!t || !t->io.read || !t->io.write || !bky_hi6526_i2c_charge_plan(reg,write,value,&plan))return BKY_I2C_ARGUMENT;
    return start_plan(t,&plan,1);
}
enum bky_i2c_result bky_i2c_transfer_protocol_start(struct bky_i2c_transfer*t,
    enum bky_hi6526_protocol_engine engine,uint16_t reg,int write,const uint8_t *v,size_t bytes)
{
    struct bky_hi6526_i2c_plan plan;
    if(!t || !t->io.read || !t->io.write || !bky_hi6526_i2c_protocol_plan(engine,reg,write,v,bytes,&plan))return BKY_I2C_ARGUMENT;
    return start_plan(t,&plan,1);
}
enum bky_i2c_result bky_i2c_transfer_hl7139_start(struct bky_i2c_transfer*t,
    uint8_t reg,int write,uint8_t value,size_t bytes,int event)
{
    struct bky_hi6526_i2c_plan plan;
    if(!t || !t->io.read || !t->io.write || (event!=0 && event!=1))return BKY_I2C_ARGUMENT;
    if(event) {
        if(write || bytes!=1 || !bky_hl7139_event_plan(reg,&plan))return BKY_I2C_ARGUMENT;
    } else if(!bky_hl7139_i2c_plan(reg,write,value,bytes,&plan))return BKY_I2C_ARGUMENT;
    return start_plan(t,&plan,0);
}
enum bky_i2c_result bky_i2c_transfer_path_start(struct bky_i2c_transfer *t,uint16_t reg,int write,uint8_t value)
{
    struct bky_hi6526_i2c_plan plan;
    if(!t || !t->io.read || !t->io.write || !bky_hi6526_i2c_path_plan(reg,write,value,&plan))return BKY_I2C_ARGUMENT;
    return start_plan(t,&plan,1);
}
enum bky_i2c_result bky_i2c_transfer_irq(struct bky_i2c_transfer*t)
{
    if(!t || !t->io.read || !t->io.write)return BKY_I2C_ARGUMENT;
    if(t->result!=BKY_I2C_PENDING)return t->result;
    uint32_t status=rd(t,IRQ_STATUS);
    if(status==UINT32_MAX)return fail(t,BKY_I2C_UNAVAILABLE);
    if(status&(IRQ_ERROR|IRQ_FIFO_ERROR)) {
        if(status&IRQ_ERROR)t->error_source=rd(t,ERROR_SOURCE);
        wr(t,IRQ_CLEAR,status&(IRQ_ERROR|IRQ_FIFO_ERROR));
        return fail(t,BKY_I2C_TRANSFER_ERROR);
    }
    if(t->phase) {
        for(unsigned i=0;i<sizeof(t->data) && t->received<t->plan.receive_bytes;i++) {
            uint32_t state=rd(t,FIFO_STATE);
            if(state==UINT32_MAX)return fail(t,BKY_I2C_UNAVAILABLE);
            if(state&RX_EMPTY)break;
            uint32_t value=rd(t,RECEIVE);
            if(value==UINT32_MAX)return fail(t,BKY_I2C_UNAVAILABLE);
            t->data[t->received++]=(uint8_t)value;
        }
    }
    if(status&IRQ_RX)wr(t,IRQ_CLEAR,IRQ_RX);
    if(!(status&IRQ_DONE))return t->result;
    wr(t,IRQ_MASK,0);wr(t,IRQ_CLEAR,IRQ_DONE);
    if(!t->phase) {t->phase=1;return begin_phase(t);}
    if(t->received!=t->plan.receive_bytes)return fail(t,BKY_I2C_SHORT_READ);
    uint32_t fifo=rd(t,FIFO_STATE),state=rd(t,STATE);
    if(fifo==UINT32_MAX || state==UINT32_MAX)return fail(t,BKY_I2C_UNAVAILABLE);
    if(!(fifo&RX_EMPTY) || !(fifo&TX_EMPTY) || (state&0x1f))return fail(t,BKY_I2C_NOT_READY);
    t->result=BKY_I2C_DONE;return t->result;
}
enum bky_i2c_result bky_i2c_transfer_timeout(struct bky_i2c_transfer*t)
{
    if(!t || !t->io.read || !t->io.write)return BKY_I2C_ARGUMENT;
    return t->result==BKY_I2C_PENDING?fail(t,BKY_I2C_TIMEOUT):t->result;
}
int bky_i2c_transfer_copy(const struct bky_i2c_transfer*t,uint8_t*out,size_t bytes)
{
    if(!t || !out || t->result!=BKY_I2C_DONE || bytes!=t->received)return 0;
    for(size_t i=0;i<bytes;i++)out[i]=t->data[i];
    return 1;
}
