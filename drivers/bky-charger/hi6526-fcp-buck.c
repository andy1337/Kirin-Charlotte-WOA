/* SPDX-License-Identifier: GPL-2.0-only */
/* Native huawei_charger:fcp_start_charging, HI6526 chip_init9V, voltage
 * checking and adapter reset, adapted to warm BUCK and bounded normal charge.
 * No cold/global init, new authentication result, GPIO or Windows binding. */
#include "hi6526-fcp-buck.h"
#include "hi6526-path-plan.h"
#include "hi6526-path-native.h"
#include "charge-access.h"
#include "accp-native.h"
#define A(n) BKY_ACCP_##n
#define P(n) BKY_PATH_##n
static int rd(struct bky_fcp_buck *s,uint16_t reg,uint8_t *out)
{s->last_register=reg;return s->io.read(s->io.context,reg,out)>0;}
static enum bky_fcp_result field(struct bky_fcp_buck *s,struct bky_hi6526_field f,int pulse)
{
    if(!f.mask || (f.mask&~bky_main_path_write_mask(f.reg)) || f.shift>7 ||
       (((unsigned)f.value<<f.shift)&~(unsigned)f.mask))return BKY_FCP_ARGUMENT;
    uint8_t before,after;if(!rd(s,f.reg,&before))return BKY_FCP_IO;
    uint8_t expected=(uint8_t)((before&~f.mask)|(f.value<<f.shift));
    s->touched=1;s->writes++;
    if(s->io.write(s->io.context,f.reg,expected)<=0)return BKY_FCP_IO;
    if(pulse){s->kicks++;s->last_kick_us=s->io.now_us(s->io.context);return BKY_FCP_OK;}
    if(!rd(s,f.reg,&after))return BKY_FCP_IO;
    if((after&f.mask)!=(expected&f.mask))return BKY_FCP_VERIFY;
    s->verified++;return BKY_FCP_OK;
}
static enum bky_fcp_result set(struct bky_fcp_buck *s,unsigned reg,unsigned mask,unsigned shift,unsigned value)
{return field(s,(struct bky_hi6526_field){(uint16_t)reg,(uint8_t)mask,(uint8_t)shift,(uint8_t)value},0);}
static enum bky_fcp_result kick(struct bky_fcp_buck *s)
{return field(s,(struct bky_hi6526_field){P(V510_WATCHDOG_SOFT_RST_REG),P(WD_RST_N_MSK),0,1},1);}
static enum bky_fcp_result supervise(struct bky_fcp_buck *s)
{
    uint64_t now=s->io.now_us(s->io.context);
    if(s->charge_active && (!s->charge_policy_us || now<s->charge_policy_us ||
       now-s->charge_policy_us>3000000))return BKY_FCP_STALE;
    if(now<s->last_alive_us || s->io.approve(s->io.context,s->phase)<=0)return BKY_FCP_GUARD;
    s->last_alive_us=now;
    if(s->watchdog_owned && now-s->last_kick_us>=1000000)return kick(s);
    return BKY_FCP_OK;
}
static enum bky_fcp_result delay(struct bky_fcp_buck *s,unsigned us)
{
    while(us) {
        enum bky_fcp_result r=supervise(s);if(r!=BKY_FCP_OK)return r;
        unsigned n=us>1000?1000:us;s->io.delay_us(s->io.context,n);us-=n;
    }
    return supervise(s);
}
static enum bky_fcp_result write_supervised(struct bky_fcp_buck *s,unsigned reg,unsigned mask,unsigned shift,unsigned value)
{
    enum bky_fcp_result r=supervise(s);
    return r==BKY_FCP_OK?set(s,reg,mask,shift,value):r;
}
static enum bky_fcp_result buck5_table(struct bky_fcp_buck *s)
{
    const struct {const struct bky_charge_native_row *p;unsigned count;} tables[]={
        {BkyPath_v510_buck_common_opt_regs,sizeof(BkyPath_v510_buck_common_opt_regs)/sizeof(BkyPath_v510_buck_common_opt_regs[0])},
        {BkyPath_v510_buck_5v_extra_opt_regs,sizeof(BkyPath_v510_buck_5v_extra_opt_regs)/sizeof(BkyPath_v510_buck_5v_extra_opt_regs[0])}};
    for(unsigned i=0;i<2;i++)for(unsigned j=0;j<tables[i].count;j++) {
        const struct bky_charge_native_row *f=&tables[i].p[j];
        enum bky_fcp_result r=delay(s,(unsigned)f->before_ms*1000);
        if(r==BKY_FCP_OK)r=write_supervised(s,f->reg,f->mask,f->shift,f->value);
        if(r==BKY_FCP_OK)r=delay(s,(unsigned)f->after_ms*1000);
        if(r!=BKY_FCP_OK)return r;
    }
    return BKY_FCP_OK;
}
static enum bky_fcp_result range(struct bky_fcp_buck *s,unsigned code)
{
    enum bky_fcp_result r=write_supervised(s,P(CHG_OVP_VOLTAGE_REG),P(CHG_BUCK_OVP_VOLTAGE_MSK),P(CHG_BUCK_OVP_VOLTAGE_SHIFT),code);
    if(r==BKY_FCP_OK)r=write_supervised(s,P(CHG_UVP_VOLTAGE_REG),P(CHG_BUCK_UVP_VOLTAGE_MSK),P(CHG_BUCK_UVP_VOLTAGE_SHIFT),0);
    if(r==BKY_FCP_OK)r=write_supervised(s,P(CHG_VBUS_VSET_REG),P(VBUS_VSET_MSK),P(VBUS_VSET_SHIFT),code);
    return r;
}
static enum bky_fcp_result mode_readback(struct bky_fcp_buck *s,int charging)
{
    const uint16_t regs[]={0xf1,0xf2,0xfd,0xfc,0x294};const uint8_t masks[]={0x11,0x20,1,1,0xc0};
    enum bky_fcp_result first=BKY_FCP_OK;
    for(unsigned i=0;i<5;i++) {
        uint8_t v;if(!rd(s,regs[i],&v)){if(first==BKY_FCP_OK)first=BKY_FCP_IO;}
        else if((v&masks[i])!=(i==0 && charging?0x10:0) && first==BKY_FCP_OK)first=BKY_FCP_VERIFY;
    }
    return first;
}
static enum bky_fcp_result off_readback(struct bky_fcp_buck *s)
{return mode_readback(s,0);}
static enum bky_fcp_result warm(struct bky_fcp_buck *s,int watchdog)
{
    const uint16_t regs[]={0xfb,0xfe,0x297,0xf0,P(CHG_OTG_CFG_REG_0),0xed};
    const uint8_t mask[]={1,1,1,0x80,0x80,7},expected[]={1,0,1,0,0,0};
    for(unsigned i=0;i<6;i++) {
        uint8_t v;if(!rd(s,regs[i],&v))return BKY_FCP_IO;
        if(i==5) {
            unsigned actual=v&7;
            if(watchdog<0?(actual!=0 && actual!=6):actual!=(unsigned)watchdog)return BKY_FCP_VERIFY;
        } else if((v&mask[i])!=expected[i])return BKY_FCP_VERIFY;
    }
    return mode_readback(s,s->charge_active);
}
static enum bky_fcp_result verify_voltage_fields(struct bky_fcp_buck *s,unsigned code)
{
    const uint16_t regs[]={P(CHG_OVP_VOLTAGE_REG),P(CHG_UVP_VOLTAGE_REG),P(CHG_VBUS_VSET_REG),0x2e7,0x2d0};
    const uint8_t masks[]={0xc0,0x18,0x0c,0xff,0xf8};
    struct bky_hi6526_field input;struct bky_hi6526_input_context ctx={5000,0,0,0};
    if(!bky_hi6526_v510_input(500,&ctx,&input))return BKY_FCP_ARGUMENT;
    uint8_t expected[]={(uint8_t)(code<<6),0,(uint8_t)(code<<2),0xaf,(uint8_t)(input.value<<input.shift)};
    if(s->charge_active)expected[4]=(uint8_t)(s->charge_plan.fields[0].value<<s->charge_plan.fields[0].shift);
    for(unsigned i=0;i<5;i++) {
        uint8_t v;if(!rd(s,regs[i],&v))return BKY_FCP_IO;
        if((v&masks[i])!=expected[i])return BKY_FCP_VERIFY;
    }
    return BKY_FCP_OK;
}
static enum bky_fcp_result sample(struct bky_fcp_buck *s,uint64_t epoch,struct bky_fcp_sample *out)
{
    struct bky_fcp_sample r;
    if(s->io.sample(s->io.context,&r)<=0)return BKY_FCP_IO;
    uint64_t now=s->io.now_us(s->io.context);
    if(!r.valid || r.detached>1 || !r.started_us || r.started_us<epoch || r.completed_us<r.started_us ||
       r.completed_us>now || now<s->last_alive_us || now-r.completed_us>50000 || r.completed_us<=s->last_sample.completed_us ||
       r.started_us<=s->last_sample.started_us)return BKY_FCP_STALE;
    s->last_sample=r;*out=r;return BKY_FCP_OK;
}
int bky_fcp_voltage_in_window(unsigned requested,unsigned measured)
{
    return (requested==5000 || requested==9000) &&
        measured>requested-A(FCP_ADAPTER_VOL_CHECK_ERROR) && measured<requested+A(FCP_ADAPTER_VOL_CHECK_ERROR);
}
static int absent(const struct bky_fcp_sample *r)
{return r->detached && r->vbus_mv<800 && r->vusb_mv<800;}
static int matches(const struct bky_fcp_sample *r,unsigned mv)
{return !r->detached && bky_fcp_voltage_in_window(mv,r->vbus_mv) && bky_fcp_voltage_in_window(mv,r->vusb_mv);}
static enum bky_fcp_result wait_voltage(struct bky_fcp_buck *s,unsigned mv,uint64_t epoch)
{
    uint64_t start=s->io.now_us(s->io.context);
    for(unsigned i=0;i<A(FCP_ADAPTER_VOL_CHECK_TIMEOUT);i++) {
        enum bky_fcp_result r=supervise(s);if(r!=BKY_FCP_OK)return r;
        struct bky_fcp_sample v;r=sample(s,epoch,&v);if(r!=BKY_FCP_OK)return r;
        if(matches(&v,mv) || (mv==5000 && absent(&v)))return BKY_FCP_OK;
        if(v.detached)return BKY_FCP_GUARD;
        if(s->io.now_us(s->io.context)-start>=1000000)return BKY_FCP_TIMEOUT;
        r=delay(s,A(FCP_ADAPTER_VOL_CHECK_POLLTIME)*1000);if(r!=BKY_FCP_OK)return r;
    }
    return BKY_FCP_TIMEOUT;
}
static int engine_enter(void *p)
{struct bky_fcp_buck *s=p;return s->io.engine_enter(s->io.context);}
static void engine_leave(void *p)
{struct bky_fcp_buck *s=p;s->io.engine_leave(s->io.context);}
static int engine_read(void *p,uint16_t reg,uint8_t *out)
{
    struct bky_fcp_buck *s=p;struct bky_hi6526_i2c_plan plan;
    return bky_hi6526_i2c_protocol_plan(BKY_HI6526_ACCP_ENGINE,reg,0,0,1,&plan) && rd(s,reg,out);
}
static int engine_write(void *p,uint16_t reg,uint8_t v)
{
    struct bky_fcp_buck *s=p;struct bky_hi6526_i2c_plan plan;
    if(!bky_hi6526_i2c_protocol_plan(BKY_HI6526_ACCP_ENGINE,reg,1,&v,1,&plan))return 0;
    s->last_register=reg;s->writes++;return s->io.write(s->io.context,reg,v)>0;
}
static uint64_t engine_now(void *p)
{struct bky_fcp_buck *s=p;return s->io.now_us(s->io.context);}
static void engine_delay(void *p,unsigned us)
{struct bky_fcp_buck *s=p;enum bky_fcp_result r=delay(s,us);if(r!=BKY_FCP_OK)s->callback_error=r;}
static int engine_service(void *p)
{
    struct bky_fcp_buck *s=p;if(s->callback_error!=BKY_FCP_OK)return 0;
    enum bky_fcp_result r=supervise(s);if(r!=BKY_FCP_OK)s->callback_error=r;
    return r==BKY_FCP_OK;
}
static struct bky_accp_io engine_io(struct bky_fcp_buck *s)
{return (struct bky_accp_io){s,engine_enter,engine_leave,engine_read,engine_write,engine_now,engine_delay,engine_service};}
static int adapter_read(void *p,uint8_t reg,uint8_t *out,size_t bytes)
{struct bky_fcp_buck *s=p;struct bky_accp_io io=engine_io(s);return bky_accp_read(&s->engine,&io,reg,out,bytes)==BKY_ACCP_OK;}
static int adapter_write(void *p,uint8_t reg,const uint8_t *v,size_t bytes)
{struct bky_fcp_buck *s=p;struct bky_accp_io io=engine_io(s);return bky_accp_write(&s->engine,&io,reg,v,bytes)==BKY_ACCP_OK;}
static struct bky_adapter_io adapter_io(struct bky_fcp_buck *s)
{return (struct bky_adapter_io){.context=s,.read=adapter_read,.write=adapter_write,.service=engine_service};}
static enum bky_fcp_result engine_idle(struct bky_fcp_buck *s)
{
    if(s->io.engine_enter(s->io.context)<=0)return BKY_FCP_OWNER;
    uint8_t ctrl,det;enum bky_fcp_result r=BKY_FCP_OK;
    if(!engine_read(s,A(CHG_FCP_CTRL_REG),&ctrl) || !engine_read(s,A(CHG_FCP_DET_CTRL_REG),&det))r=BKY_FCP_IO;
    else if((ctrl&(A(CHG_FCP_EN_MSK)|A(CHG_FCP_MSTR_RST_MSK)|A(CHG_FCP_SNDCMD_MSK))) ||
            (det&(A(CHG_FCP_DET_EN_MSK)|A(CHG_FCP_CMP_EN_MSK))))r=BKY_FCP_OWNER;
    s->io.engine_leave(s->io.context);return r;
}
int bky_fcp_buck_init(struct bky_fcp_buck *s,const struct bky_fcp_buck_io *io)
{
    if(!s || !io || !io->claim || !io->release || !io->engine_enter || !io->engine_leave ||
       !io->read || !io->write || !io->now_us || !io->delay_us || !io->approve || !io->stop_aux || !io->sample)return 0;
    *s=(struct bky_fcp_buck){.io=*io};return 1;
}
enum bky_fcp_result bky_fcp_buck_stop(struct bky_fcp_buck *s)
{
    if(!s || !s->owned)return BKY_FCP_STATE;
    s->ready9=0;s->off_verified=0;s->aux_off_verified=(uint8_t)(s->io.stop_aux(s->io.context)>0);
    enum bky_fcp_result first=s->aux_off_verified?BKY_FCP_OK:BKY_FCP_GUARD;
    const struct bky_hi6526_field fields[]={{0xf1,0x10,4,0},{0xf1,1,0,0},{0xf2,0x20,5,0},
        {0xfd,1,0,0},{0xfc,1,0,0},{0x294,0x80,7,0},{0x294,0x40,6,0}};
    for(unsigned i=0;i<sizeof(fields)/sizeof(fields[0]);i++) {
        enum bky_fcp_result r=field(s,fields[i],0);if(first==BKY_FCP_OK && r!=BKY_FCP_OK)first=r;
    }
    enum bky_fcp_result r=off_readback(s);
    if(r==BKY_FCP_OK && s->aux_off_verified) {
        s->off_verified=1;s->charge_active=0;s->charge_may_be_on=0;s->charge_policy_us=0;
    }
    if(first==BKY_FCP_OK)first=r;
    if(first!=BKY_FCP_OK)s->latched=1;
    s->stop_error=first;return first;
}
static enum bky_fcp_result fail(struct bky_fcp_buck *s,enum bky_fcp_result r)
{
    s->error=r;s->latched=1;s->ready9=0;
    if(s->touched)(void)bky_fcp_buck_stop(s);
    return r;
}
static enum bky_fcp_result input500(struct bky_fcp_buck *s)
{
    struct bky_hi6526_field f;struct bky_hi6526_input_context c={5000,0,0,0};
    if(!bky_hi6526_v510_input(500,&c,&f))return BKY_FCP_ARGUMENT;
    return write_supervised(s,f.reg,f.mask,f.shift,f.value);
}
enum bky_fcp_result bky_fcp_buck_start(struct bky_fcp_buck *s)
{
    if(!s || !s->io.claim)return BKY_FCP_ARGUMENT;
    if(s->owned || s->latched || s->touched)return BKY_FCP_STATE;
    if(s->io.claim(s->io.context)<=0)return BKY_FCP_OWNER;
    s->owned=1;s->phase=BKY_FCP_PREFLIGHT;
    enum bky_fcp_result r=supervise(s);uint8_t identity[6];
    for(unsigned i=0;r==BKY_FCP_OK && i<6;i++)if(!rd(s,(uint16_t)(0x2c9+i),&identity[i]))r=BKY_FCP_IO;
    if(r==BKY_FCP_OK && (identity[0]!=0x36 || identity[1]!=0x35 || identity[2]!=0x32 || identity[3]!=0x36 ||
       (identity[4]|((unsigned)identity[5]<<8))!=P(CHIP_VERSION_V510)))r=BKY_FCP_IDENTITY;
    if(r==BKY_FCP_OK)r=warm(s,0);
    if(r==BKY_FCP_OK)r=engine_idle(s);
    struct bky_fcp_sample initial;
    if(r==BKY_FCP_OK)r=sample(s,s->io.now_us(s->io.context),&initial);
    if(r==BKY_FCP_OK && !matches(&initial,5000))r=BKY_FCP_GUARD;
    if(r!=BKY_FCP_OK){s->io.release(s->io.context);s->owned=0;return fail(s,r);}
    s->touched=1;r=bky_fcp_buck_stop(s);
    if(r==BKY_FCP_OK)r=input500(s); /* native0.5A detect request, V510 encodes475mA */
    if(r==BKY_FCP_OK){s->watchdog_owned=1;r=kick(s);}
    if(r==BKY_FCP_OK)r=write_supervised(s,P(V510_WATCHDOG_CTRL_REG),P(WATCHDOG_TIMER_MSK),0,6);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->phase=BKY_FCP_DETECT;struct bky_accp_io eio=engine_io(s);
    if(bky_accp_detect(&s->engine,&eio)!=BKY_ACCP_OK)return fail(s,BKY_FCP_PROTOCOL);
    struct bky_adapter_io aio=adapter_io(s);
    s->adapter_error=bky_fcp_capabilities(&aio,&s->capabilities);
    if(s->adapter_error!=BKY_ADAPTER_OK)return fail(s,BKY_FCP_PROTOCOL);
    unsigned has9=0;for(unsigned i=0;i<s->capabilities.count;i++)has9|=s->capabilities.voltage_mv[i]==9000;
    if(!has9 || s->capabilities.power_mw<4275)return fail(s,BKY_FCP_CAPABILITY);
    s->phase=BKY_FCP_TRANSITION;
    /* Native chip_init9V first configures5V analog tables, then OVP9V.
     * BUCK/HIZ/BATFET are already verified: do not toggle inherited rails. */
    r=buck5_table(s);if(r==BKY_FCP_OK)r=range(s,0);
    if(r==BKY_FCP_OK)r=write_supervised(s,P(CHG_OVP_VOLTAGE_REG),P(CHG_BUCK_OVP_VOLTAGE_MSK),P(CHG_BUCK_OVP_VOLTAGE_SHIFT),1);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->voltage_may_have_changed=1; /* BEFORE any ambiguous adapter output write */
    s->adapter_error=bky_fcp_voltage(&aio,&s->capabilities,9000);
    if(s->adapter_error!=BKY_ADAPTER_OK)return fail(s,BKY_FCP_PROTOCOL);
    s->transition_completed_us=s->io.now_us(s->io.context);
    r=wait_voltage(s,9000,s->transition_completed_us);
    if(r==BKY_FCP_OK)r=range(s,1);
    if(r==BKY_FCP_OK)r=warm(s,6);
    if(r==BKY_FCP_OK)r=verify_voltage_fields(s,1);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->ready9=1;s->last_service_us=s->io.now_us(s->io.context);s->phase=BKY_FCP_READY;
    return BKY_FCP_OK;
}
enum bky_fcp_result bky_fcp_buck_service(struct bky_fcp_buck *s)
{
    if(!s || !s->owned || !s->ready9 || s->latched)return BKY_FCP_STATE;
    s->phase=s->charge_active?BKY_FCP_CHARGING:BKY_FCP_READY;uint64_t now=s->io.now_us(s->io.context);
    if(now<s->last_service_us || now-s->last_service_us>10000000)return fail(s,BKY_FCP_STALE);
    if(s->charge_active && (!s->charge_policy_us || now<s->charge_policy_us ||
       now-s->charge_policy_us>3000000))return fail(s,BKY_FCP_STALE);
    enum bky_fcp_result r=supervise(s);if(r==BKY_FCP_OK)r=warm(s,6);
    if(r==BKY_FCP_OK)r=verify_voltage_fields(s,1);
    if(r==BKY_FCP_OK && s->charge_active)for(unsigned i=0;i<s->charge_plan.count;i++) {
        struct bky_hi6526_field f=s->charge_plan.fields[i];uint8_t v;
        if(!rd(s,f.reg,&v)){r=BKY_FCP_IO;break;}
        if((v&f.mask)!=(uint8_t)(f.value<<f.shift)){r=BKY_FCP_VERIFY;break;}
    }
    uint8_t status;struct bky_adapter_io aio=adapter_io(s);
    if(r==BKY_FCP_OK) {
        s->adapter_error=bky_fcp_status(&aio,&status);
        if(s->adapter_error!=BKY_ADAPTER_OK)r=BKY_FCP_PROTOCOL;
        else if(status&7)r=BKY_FCP_GUARD;
    }
    if(r==BKY_FCP_OK)r=wait_voltage(s,9000,s->transition_completed_us);
    if(r==BKY_FCP_OK)r=kick(s);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->last_service_us=s->io.now_us(s->io.context);return BKY_FCP_OK;
}
static enum bky_fcp_result charge_request(struct bky_fcp_buck *s,
    const struct bky_fcp_charge_source *source,struct bky_fcp_charge_plan *out)
{
    struct bky_fcp_charge_plan_request r={0};
    if(source->reading(source->context,&r)<=0)return BKY_FCP_GUARD;
    r.now_us=s->io.now_us(s->io.context);
    r.caps=&s->capabilities;r.fcp_9v_ready=s->ready9;r.protocol_owned=s->owned;
    r.vbus_mv=s->last_sample.vbus_mv;r.vusb_mv=s->last_sample.vusb_mv;
    r.source_completed_us=s->last_sample.completed_us;r.input_context.vbus_mv=r.vbus_mv;
    /* Exact running DT ceilings, independently of caller-provided votes. */
    if(r.board_input_ma>1400)r.board_input_ma=1400;
    if(r.board_charge_ma>2500)r.board_charge_ma=2500;
    enum bky_fcp_charge_plan_result result=bky_hi6526_fcp_charge_plan(&r,out);
    return result==BKY_FCP_CHARGE_PLAN_OK?BKY_FCP_OK:
        result==BKY_FCP_CHARGE_PLAN_STALE?BKY_FCP_STALE:BKY_FCP_GUARD;
}
static int same_charge_fields(const struct bky_fcp_charge_plan *a,
    const struct bky_fcp_charge_plan *b)
{
    if(a->count!=b->count)return 0;
    for(unsigned i=0;i<a->count;i++) {
        struct bky_hi6526_field x=a->fields[i],y=b->fields[i];
        if(x.reg!=y.reg || x.mask!=y.mask || x.shift!=y.shift || x.value!=y.value)return 0;
    }
    return 1;
}
enum bky_fcp_result bky_fcp_buck_charge(struct bky_fcp_buck *s,
    const struct bky_fcp_charge_source *source)
{
    if(!s || !source || !source->reading)return BKY_FCP_ARGUMENT;
    if(!s->owned || !s->ready9 || s->latched)return BKY_FCP_STATE;
    enum bky_fcp_result r=bky_fcp_buck_service(s);
    struct bky_fcp_charge_plan plan,check;
    if(r==BKY_FCP_OK)r=charge_request(s,source,&plan);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->phase=BKY_FCP_CHARGING;
    /* Identical settings need no off/on pulse; refreshed live policy is still
     * mandatory and old settings have already been verified by service(). */
    if(s->charge_active && same_charge_fields(&s->charge_plan,&plan)) {
        r=supervise(s);
        if(r!=BKY_FCP_OK)return fail(s,r);
        s->charge_plan=plan;s->charge_policy_us=s->io.now_us(s->io.context);
        return BKY_FCP_OK;
    }
    /* Disable first when changing ceilings. Keep 'may be on' until the OFF
     * readback proves completion, including committed-write/lost-ACK cases. */
    r=write_supervised(s,0xf1,0x10,4,0);
    if(r==BKY_FCP_OK)r=off_readback(s);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->charge_active=0;s->charge_may_be_on=0;s->off_verified=1;
    for(unsigned i=0;r==BKY_FCP_OK && i+1<plan.count;i++) {
        r=supervise(s);
        if(r==BKY_FCP_OK)r=field(s,plan.fields[i],0);
    }
    if(r==BKY_FCP_OK)r=warm(s,6);
    /* Fresh ADC and a second full policy snapshot immediately before enable.
     * If a vote changed, leave charge OFF and latch instead of enabling an
     * obsolete plan or spinning until an unstable source happens to pass. */
    if(r==BKY_FCP_OK)r=wait_voltage(s,9000,s->transition_completed_us);
    if(r==BKY_FCP_OK)r=charge_request(s,source,&check);
    if(r==BKY_FCP_OK && !same_charge_fields(&plan,&check))r=BKY_FCP_GUARD;
    if(r==BKY_FCP_OK)r=supervise(s);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->charge_may_be_on=1;s->off_verified=0;
    r=field(s,plan.fields[plan.count-1],0);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->charge_active=1;s->charge_plan=check;
    s->charge_policy_us=s->io.now_us(s->io.context);
    return BKY_FCP_OK;
}
static enum bky_fcp_result reset_control_locked(struct bky_fcp_buck *s,int enable)
{
    uint8_t before,after;const uint8_t mask=A(CHG_FCP_EN_MSK)|A(CHG_FCP_MSTR_RST_MSK)|A(CHG_FCP_SNDCMD_MSK);
    if(!engine_read(s,A(CHG_FCP_CTRL_REG),&before))return BKY_FCP_IO;
    uint8_t v=(uint8_t)((before&~mask)|(enable?(A(CHG_FCP_EN_MSK)|A(CHG_FCP_MSTR_RST_MSK)):0));
    if(enable){s->reset_pending=1;s->engine.ready=0;}
    if(!engine_write(s,A(CHG_FCP_CTRL_REG),v))return BKY_FCP_IO;
    /* Reset is a trigger: do not invent a stable asserted-bit readback.
     * A new physical5V measurement establishes source reset completion. */
    if(enable)return BKY_FCP_OK;
    if(!engine_read(s,A(CHG_FCP_CTRL_REG),&after))return BKY_FCP_IO;
    if(after&mask)return BKY_FCP_VERIFY;
    s->reset_pending=0;return BKY_FCP_OK;
}
static enum bky_fcp_result reset_control(struct bky_fcp_buck *s,int enable)
{
    if(s->io.engine_enter(s->io.context)<=0)return BKY_FCP_OWNER;
    enum bky_fcp_result r=reset_control_locked(s,enable);
    s->io.engine_leave(s->io.context);return r;
}
enum bky_fcp_result bky_fcp_buck_recover(struct bky_fcp_buck *s)
{
    if(!s || !s->owned || !s->touched)return BKY_FCP_STATE;
    s->phase=BKY_FCP_RECOVER;s->recovered5=0;s->callback_error=BKY_FCP_OK;
    enum bky_fcp_result r=bky_fcp_buck_stop(s);if(r!=BKY_FCP_OK)return fail(s,r);
    r=supervise(s);if(r!=BKY_FCP_OK)return fail(s,r);
    struct bky_fcp_sample before;r=sample(s,s->io.now_us(s->io.context),&before);
    if(r!=BKY_FCP_OK)return fail(s,r);
    if(s->voltage_may_have_changed && !absent(&before)) {
        /* Native reset temporarily uses12V OVP. Raise it BEFORE changing
         * VSET or touching reset, never lower OVP while source may be9V. */
        r=write_supervised(s,P(CHG_OVP_VOLTAGE_REG),P(CHG_BUCK_OVP_VOLTAGE_MSK),P(CHG_BUCK_OVP_VOLTAGE_SHIFT),2);
        if(r==BKY_FCP_OK)r=write_supervised(s,P(CHG_VBUS_VSET_REG),P(VBUS_VSET_MSK),P(VBUS_VSET_SHIFT),0);
        if(r==BKY_FCP_OK)r=reset_control(s,1);
        uint64_t epoch=s->io.now_us(s->io.context);
        if(r==BKY_FCP_OK)r=wait_voltage(s,5000,epoch);
        /* Deassert owned reset even after a timeout/veto; preserve the first
         * failure and retain the full path lease until measured recovery. */
        enum bky_fcp_result cleanup=reset_control(s,0);
        if(r==BKY_FCP_OK)r=cleanup;
        if(r!=BKY_FCP_OK)return fail(s,r);
    } else if(!matches(&before,5000) && !absent(&before))return fail(s,BKY_FCP_VERIFY);
    if(s->reset_pending){r=reset_control(s,0);if(r!=BKY_FCP_OK)return fail(s,r);}
    /* The old voltage request is now canceled and5V/absence measured.
     * Later BUCK recipe failure must not require an already released engine
     * to issue another reset; full recipe completion is tracked separately. */
    s->voltage_may_have_changed=0;
    if(s->engine.owned) {
        struct bky_accp_io eio=engine_io(s);
        if(bky_accp_release(&s->engine,&eio)!=BKY_ACCP_OK)return fail(s,BKY_FCP_PROTOCOL);
    }
    r=buck5_table(s);if(r==BKY_FCP_OK)r=range(s,0);
    if(r==BKY_FCP_OK)r=input500(s);
    if(r==BKY_FCP_OK)r=warm(s,s->watchdog_owned?-1:0);
    if(r==BKY_FCP_OK)r=verify_voltage_fields(s,0);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->recovered5=1;s->voltage_may_have_changed=0;return BKY_FCP_OK;
}
enum bky_fcp_result bky_fcp_buck_release(struct bky_fcp_buck *s)
{
    if(!s || !s->owned || !s->recovered5 || s->voltage_may_have_changed || s->reset_pending || s->engine.owned)return BKY_FCP_STATE;
    s->phase=BKY_FCP_RECOVER;
    enum bky_fcp_result r=bky_fcp_buck_stop(s);if(r==BKY_FCP_OK)r=supervise(s);
    struct bky_fcp_sample v;if(r==BKY_FCP_OK)r=sample(s,s->io.now_us(s->io.context),&v);
    if(r==BKY_FCP_OK && !matches(&v,5000) && !absent(&v))r=BKY_FCP_VERIFY;
    if(r==BKY_FCP_OK)r=warm(s,s->watchdog_owned?-1:0);
    if(r==BKY_FCP_OK)r=verify_voltage_fields(s,0);
    if(r==BKY_FCP_OK && s->watchdog_owned)r=set(s,P(V510_WATCHDOG_CTRL_REG),P(WATCHDOG_TIMER_MSK),0,0);
    if(r!=BKY_FCP_OK)return fail(s,r);
    s->watchdog_owned=0;s->io.release(s->io.context);s->owned=0;return BKY_FCP_OK;
}
