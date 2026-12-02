/* SPDX-License-Identifier: GPL-2.0-only */
#include "hl7139-device.h"
#include "hl7139-native.h"
#define H(n) BKY_HL7139_##n
static int read1(struct bky_hl7139_device *d,uint8_t r,uint8_t *v)
{return d->io.read(d->io.context,r,v,1);}
static enum bky_hl7139_result field(struct bky_hl7139_device *d,struct bky_hl7139_field f)
{
    uint8_t old,actual;
    if(!f.mask || (f.mask&~bky_hl7139_write_mask(f.reg)) || f.shift>7 ||
       ((unsigned)f.value<<f.shift)&~(unsigned)f.mask)return BKY_HL_ARGUMENT;
    if(!read1(d,f.reg,&old))return BKY_HL_IO;
    uint8_t value=(uint8_t)((old&~f.mask)|(f.value<<f.shift));
    d->writes++;
    if(!d->io.write(d->io.context,f.reg,value))return BKY_HL_IO;
    if(!read1(d,f.reg,&actual))return BKY_HL_IO;
    return (actual&f.mask)==(value&f.mask)?BKY_HL_OK:BKY_HL_VERIFY;
}
int bky_hl7139_device_init(struct bky_hl7139_device *d,const struct bky_hl7139_io *io,
    const struct bky_hl7139_board *board)
{
    struct bky_hl7139_config check;
    if(!d || !io || !io->claim || !io->release || !io->read || !io->write || !io->supervise ||
       !io->events || !io->event_policy || !bky_hl7139_config_build(board,2,BKY_HL7139_SC,&check))return 0;
    *d=(struct bky_hl7139_device){.io=*io,.board=*board};return 1;
}
enum bky_hl7139_result bky_hl7139_claim(struct bky_hl7139_device *d)
{
    if(!d || !d->io.claim)return BKY_HL_ARGUMENT;
    if(d->owned || d->latched)return BKY_HL_STATE;
    if(!d->io.claim(d->io.context))return BKY_HL_BUSY;
    uint8_t id,control;enum bky_hl7139_result r=BKY_HL_OK;
    if(!read1(d,H(DEVICE_ID_REG),&id) || !read1(d,H(CTRL0_REG),&control))r=BKY_HL_IO;
    else if(!bky_hl7139_identity(id,&d->revision))r=BKY_HL_IDENTITY;
    else if(control&H(CTRL0_CHG_EN_MASK))r=BKY_HL_BUSY;
    if(r!=BKY_HL_OK) {d->io.release(d->io.context);return r;}
    d->owned=1;d->off_verified=1;return BKY_HL_OK;
}
enum bky_hl7139_result bky_hl7139_stop(struct bky_hl7139_device *d)
{
    if(!d || !d->owned)return BKY_HL_STATE;
    uint8_t old,actual;d->off_verified=0;
    enum bky_hl7139_result r=BKY_HL_IO;
    if(read1(d,H(CTRL0_REG),&old)) {
        d->writes++;
        int wrote=d->io.write(d->io.context,H(CTRL0_REG),(uint8_t)(old&~H(CTRL0_CHG_EN_MASK)));
        if(read1(d,H(CTRL0_REG),&actual)) {
            if(!(actual&H(CTRL0_CHG_EN_MASK))) {d->off_verified=1;d->may_be_on=0;}
            r=!wrote?BKY_HL_IO:!d->off_verified?BKY_HL_VERIFY:BKY_HL_OK;
        }
    }
    if(r!=BKY_HL_OK)d->latched=1;
    d->stop_error=r;return r;
}
static enum bky_hl7139_result fail(struct bky_hl7139_device *d,enum bky_hl7139_result r)
{
    d->latched=1;d->last_error=r;
    /* Preserve the primary error independently from the shutdown result. */
    (void)bky_hl7139_stop(d);return r;
}
enum bky_hl7139_result bky_hl7139_configure(struct bky_hl7139_device *d,enum bky_hl7139_mode mode)
{
    if(!d || !d->owned || d->latched || d->may_be_on || d->configured)return BKY_HL_STATE;
    struct bky_hl7139_config c;
    if(!bky_hl7139_config_build(&d->board,d->revision,mode,&c))return BKY_HL_ARGUMENT;
    uint8_t ctrl;
    if(!read1(d,H(CTRL0_REG),&ctrl))return fail(d,BKY_HL_IO);
    if(ctrl&H(CTRL0_CHG_EN_MASK))return fail(d,BKY_HL_STATE);
    for(unsigned i=0;i<c.count;i++) {
        if(!d->io.supervise(d->io.context,mode,c.watchdog_ms,0))return fail(d,BKY_HL_GUARD);
        enum bky_hl7139_result r=field(d,c.field[i]);if(r!=BKY_HL_OK)return fail(d,r);
    }
    d->config=c;
    /* Mark before callback: a callback may partially arm and report failure.
     * Release must still quiesce it. No event data is read/cleared here. */
    d->armed=1;
    if(!d->io.events(d->io.context,1,d->board.poll_irq))return fail(d,BKY_HL_GUARD);
    enum bky_hl7139_result r=field(d,(struct bky_hl7139_field){H(INT_MSK_REG),255,0,d->board.poll_irq?255:0});
    if(r!=BKY_HL_OK)return fail(d,r);
    d->configured=1;return BKY_HL_OK;
}
static enum bky_hl7139_result capture(struct bky_hl7139_device *d)
{
    const uint8_t regs[3]={H(INT_REG),H(STATUS_A_REG),H(STATUS_B_REG)};
    d->event_valid=0;
    for(unsigned i=0;i<3;i++) {
        uint8_t v;
        if(!read1(d,regs[i],&v))return BKY_HL_IO;
        d->event_last[i]=v;d->event_latched[i]|=v;d->event_valid|=(uint8_t)(1U<<i);d->event_reads++;
        /* Preserve fatal bits even if a later read-to-clear read fails. */
        d->faults|=bky_hl7139_faults(i==0?v:0,i==1?v:0,i==2?v:0);
    }
    int accepted=d->io.event_policy(d->io.context,d->event_last);
    return d->faults || !accepted?BKY_HL_FAULT:BKY_HL_OK;
}
static enum bky_hl7139_result verify_config(struct bky_hl7139_device *d)
{
    uint8_t mask[0x41]={0},expected[0x41]={0};
    for(unsigned i=0;i<d->config.count;i++) {
        struct bky_hl7139_field f=d->config.field[i];
        if(f.reg>=sizeof(mask))return BKY_HL_ARGUMENT;
        mask[f.reg]|=f.mask;expected[f.reg]=(uint8_t)((expected[f.reg]&~f.mask)|(f.value<<f.shift));
    }
    mask[H(INT_MSK_REG)]=255;expected[H(INT_MSK_REG)]=d->board.poll_irq?255:0;
    for(unsigned i=0;i<sizeof(mask);i++)if(mask[i]) {
        uint8_t actual;if(!read1(d,(uint8_t)i,&actual))return BKY_HL_IO;
        if((actual&mask[i])!=expected[i])return BKY_HL_VERIFY;
    }
    /* Native default close_ibat_ocp=0. Never enable when inherited hardware
     * OVP/OCP was disabled, and never silently repair these protection bits. */
    const uint8_t regs[]={H(VBAT_REG_REG),H(IBAT_REG_REG),H(VIN_OVP_REG),H(IIN_REG_REG),H(CTRL1_REG)};
    const uint8_t bits[]={H(VBAT_REG_VBAT_OVP_DIS_MASK),H(IBAT_REG_IBAT_OCP_DIS_MASK),
        H(VIN_OVP_VIN_OVP_DIS_MASK),H(IIN_REG_IIN_OCP_DIS_MASK),H(CTRL1_VOUT_OVP_DIS_MASK)};
    for(unsigned i=0;i<sizeof(regs);i++) {
        uint8_t v;if(!read1(d,regs[i],&v))return BKY_HL_IO;
        if(v&bits[i])return BKY_HL_GUARD;
    }
    return BKY_HL_OK;
}
enum bky_hl7139_result bky_hl7139_enable(struct bky_hl7139_device *d)
{
    if(!d || !d->owned || !d->configured || !d->armed || d->latched || d->may_be_on)return BKY_HL_STATE;
    enum bky_hl7139_result r=verify_config(d);
    if(r!=BKY_HL_OK)return fail(d,r);
    r=capture(d);if(r!=BKY_HL_OK)return fail(d,r);
    if(!d->io.supervise(d->io.context,(enum bky_hl7139_mode)d->config.mode,d->config.watchdog_ms,1))return fail(d,BKY_HL_GUARD);
    /* A write may have reached silicon even when its ACK was lost. */
    d->may_be_on=1;d->off_verified=0;
    r=field(d,(struct bky_hl7139_field){H(CTRL0_REG),H(CTRL0_CHG_EN_MASK),H(CTRL0_CHG_EN_SHIFT),1});
    if(r!=BKY_HL_OK)return fail(d,r);
    return BKY_HL_OK;
}
enum bky_hl7139_result bky_hl7139_service(struct bky_hl7139_device *d)
{
    if(!d || !d->owned || !d->configured || d->latched)return BKY_HL_STATE;
    enum bky_hl7139_result r=capture(d);if(r!=BKY_HL_OK)return fail(d,r);
    if(!d->io.supervise(d->io.context,(enum bky_hl7139_mode)d->config.mode,d->config.watchdog_ms,d->may_be_on))return fail(d,BKY_HL_GUARD);
    uint8_t ctrl;if(!read1(d,H(CTRL0_REG),&ctrl))return fail(d,BKY_HL_IO);
    if(!!(ctrl&H(CTRL0_CHG_EN_MASK))!=!!d->may_be_on)return fail(d,BKY_HL_VERIFY);
    return BKY_HL_OK;
}
enum bky_hl7139_result bky_hl7139_snapshot(struct bky_hl7139_device *d,struct bky_hl7139_adc *out)
{
    if(!d || !d->owned || !d->configured || d->latched || !out)return BKY_HL_STATE;
    uint8_t mode,enabled,raw[13];
    if(!read1(d,H(CTRL3_REG),&mode) || !read1(d,H(ADC_CTRL0_REG),&enabled) ||
       !d->io.read(d->io.context,H(ADC_VIN_0_REG),raw,sizeof(raw)))return fail(d,BKY_HL_IO);
    if(!(enabled&H(ADC_CTRL0_ADC_READ_EN_MASK)) || !!(mode&H(CTRL3_DEV_MODE_MASK))!=!!d->config.mode)return fail(d,BKY_HL_VERIFY);
    if(!bky_hl7139_adc_decode(raw,sizeof(raw),mode,d->board.sense_config,d->board.sense_actual,out))return fail(d,BKY_HL_ARGUMENT);
    return BKY_HL_OK;
}
enum bky_hl7139_result bky_hl7139_release(struct bky_hl7139_device *d)
{
    if(!d || !d->owned)return BKY_HL_STATE;
    enum bky_hl7139_result r=bky_hl7139_stop(d);
    if(!d->off_verified)return r;
    if(d->armed) {
        enum bky_hl7139_result mask=field(d,(struct bky_hl7139_field){H(INT_MSK_REG),255,0,255});
        if(mask!=BKY_HL_OK)return fail(d,mask);
        if(!d->io.events(d->io.context,0,d->board.poll_irq))return fail(d,BKY_HL_GUARD);
        d->armed=0;
    }
    d->io.release(d->io.context);d->owned=0;d->configured=0;
    /* Fault latch persists; explicit re-init is required for a new session. */
    return r;
}
