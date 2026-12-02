/* SPDX-License-Identifier: GPL-2.0-only */
/* hisi_scharger_v600_base.c: hi6526_adc_enable/get_adc_value/wait_for_adc.
 * Native single-shot sequence, with checked I/O, ownership refusal,
 * freshness observation, bounded polling and verified rollback. */
#include "hi6526-adc-session.h"
#include "hi6526-registers.h"
enum { CTRL0=BKY_HI6526_ADC_CTRL0,START=BKY_HI6526_ADC_START,
       CTRL1=BKY_HI6526_ADC_CTRL1,HIGH=BKY_HI6526_ADC_HIGH,LOW=BKY_HI6526_ADC_LOW,
       STATUS=BKY_HI6526_ADC_STATUS,DATA=BKY_HI6526_ADC_DATA,
       SC=BKY_HI6526_SC_MODE,LVC=BKY_HI6526_LVC_MODE };
static const uint16_t saved_registers[]={CTRL0,START,CTRL1,HIGH,LOW};
static int read_saved(const struct bky_hi6526_adc_io *io,uint8_t *saved,
    struct bky_hi6526_adc_diagnostic *d)
{
    for(unsigned i=0;i<5;i++) {
        if(!io->read(io->context,saved_registers[i],saved+i))return 0;
        d->controls[i]=saved[i];d->observed_mask|=(uint8_t)(1U<<i);
    }
    return 1;
}
static int cleanup(const struct bky_hi6526_adc_io *io,const uint8_t *saved)
{
    int ok=1;uint8_t current=0;
    /* Never restore an inherited active ADC. Preflight required CTRL0=0/10
     * and START.bit0=0. Stop our conversion, then native HKADC-off delay. */
    if(!io->read(io->context,CTRL0,&current))return 0;
    if(current!=0 && current!=0x10 && current!=0x80 && current!=0x90)
        return 0; /* Unexpected owner/configuration: no blind overwrite. */
    if(!io->write(io->context,START,saved[1]))ok=0;
    if(!io->write(io->context,CTRL0,(uint8_t)(current&~0x10U)))ok=0;
    io->delay_us(io->context,1000);
    if(!io->write(io->context,CTRL0,0))ok=0;
    for(unsigned i=2;i<5;i++)
        if(!io->write(io->context,saved_registers[i],saved[i]))ok=0;
    if(saved[0] && !io->write(io->context,CTRL0,saved[0]))ok=0;
    for(unsigned i=0;i<5;i++) {
        uint8_t value=0;
        if(!io->read(io->context,saved_registers[i],&value) || value!=saved[i])ok=0;
    }
    return ok;
}
enum bky_hi6526_adc_result bky_hi6526_adc_single(
    struct bky_hi6526_adc_session *session,const struct bky_hi6526_adc_io *io,
    uint32_t chip_id,uint16_t revision,unsigned channel,
    struct bky_hi6526_adc_sample *sample,
    struct bky_hi6526_adc_diagnostic *diagnostic)
{
    uint8_t low=0,high=0,saved[5]={0},sc=0,lvc=0,status=0;
    struct bky_hi6526_adc_diagnostic d={0};
    struct bky_hi6526_adc_sample value={0};
    enum bky_hi6526_adc_result result=BKY_ADC_IO;
    if(!session || !io || !sample || !diagnostic || !io->acquire || !io->release ||
       !io->read || !io->write || !io->delay_us || !io->now_us ||
       !bky_hi6526_adc_select(channel,&low,&high))return BKY_ADC_ARGUMENT;
    if(chip_id!=0x36323536U || revision!=0x1005)return BKY_ADC_UNSUPPORTED_ID;
    if(session->faulted)return BKY_ADC_FAULTED;
    if(!io->acquire(io->context))return BKY_ADC_BUSY;
    if(!read_saved(io,saved,&d) || !io->read(io->context,SC,&sc))goto done;
    d.sc=sc;d.observed_mask|=0x20;
    if(!io->read(io->context,LVC,&lvc))goto done;
    d.lvc=lvc;d.observed_mask|=0x40;
    /* Native SC/LVC mode bits are bit0. Never disable another engine or
     * reuse its loop sample. SOH uses CTRL1=60/HIGH=0/LOW=40. */
    if((saved[0]!=0 && saved[0]!=0x10) || (saved[1]&1) || (sc&1) || (lvc&1) ||
       (saved[2]==0x60 && saved[3]==0 && saved[4]==0x40)) {
        result=BKY_ADC_BUSY;goto done;
    }
    /* Mark changed BEFORE the first attempt: a failed bus write may have
     * reached hardware. Cleanup must run even when completion is unknown. */
    d.changed=1;
    if(!io->write(io->context,LOW,low) || !io->write(io->context,HIGH,high) ||
       !io->write(io->context,START,saved[1]) ||
       !io->write(io->context,CTRL1,0x63) ||
       !io->write(io->context,CTRL0,0x10) ||
       !io->write(io->context,CTRL0,0x90))goto done;
    if(!io->read(io->context,STATUS,&status))goto done;
    d.status=status;
    if(status&1) {result=BKY_ADC_PULSE_INVALID;goto done;}
    if(status&0x10) {result=BKY_ADC_STALE_STATUS;goto done;}
    value.started_us=io->now_us(io->context);
    if(!io->write(io->context,START,(uint8_t)(saved[1]|1)))goto done;
    result=BKY_ADC_TIMEOUT;
    for(unsigned i=0;i<10;i++) {
        uint64_t now=io->now_us(io->context);
        if(now<value.started_us || now-value.started_us>=10000)break;
        d.polls++;
        if(!io->read(io->context,STATUS,&status)) {result=BKY_ADC_IO;break;}
        d.status=status;now=io->now_us(io->context);
        if(now<value.started_us || now-value.started_us>=10000)break;
        if(status&1) {result=BKY_ADC_PULSE_INVALID;break;}
        if(bky_hi6526_adc_ready(status)) {
            if(!io->read(io->context,(uint16_t)(DATA+channel*2),&value.low) ||
               !io->read(io->context,(uint16_t)(DATA+channel*2+1),&value.high)) {
                result=BKY_ADC_IO;break;
            }
            value.completed_us=io->now_us(io->context);
            if(value.completed_us<value.started_us || value.completed_us-value.started_us>=10000)
                break;
            value.channel=(uint8_t)channel;value.polls=d.polls;value.status=status;
            result=bky_hi6526_adc_decode(channel,value.low,value.high,0,&value.value)?
                BKY_ADC_OK:BKY_ADC_ARGUMENT;
            break;
        }
        io->delay_us(io->context,1000);
    }
done:
    d.primary=result;
    if(d.changed) {
        d.cleanup_complete=(uint8_t)cleanup(io,saved);
        if(!d.cleanup_complete) {session->faulted=1;result=BKY_ADC_CLEANUP_FAILED;}
    }
    io->release(io->context);*diagnostic=d;
    if(result==BKY_ADC_OK)*sample=value;
    return result;
}
