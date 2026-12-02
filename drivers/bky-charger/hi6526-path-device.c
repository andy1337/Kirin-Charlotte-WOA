/* SPDX-License-Identifier: GPL-2.0-only */
#include "hi6526-path-device.h"
#include "hi6526-path-native.h"
#define P(n) BKY_PATH_##n
static int rd(struct bky_main_path *s,uint16_t reg,uint8_t *v)
{s->last_register=reg;return s->io.read(s->io.context,reg,v);}
static enum bky_path_result field(struct bky_main_path *s,struct bky_hi6526_field f,int pulse)
{
    if(!f.mask || (f.mask&~bky_main_path_write_mask(f.reg)) || f.shift>7 ||
       (((unsigned)f.value<<f.shift)&~(unsigned)f.mask))return BKY_PATH_ARGUMENT;
    uint8_t before,after;if(!rd(s,f.reg,&before))return BKY_PATH_IO;
    uint8_t expected=(uint8_t)((before&~f.mask)|(f.value<<f.shift));
    s->touched=1;s->writes++;
    if(f.reg==P(CHG_ANTI_REVERBST_REG) && (f.mask&P(CHG_ANTI_REVERBST_EN_MSK)) &&
       !(expected&P(CHG_ANTI_REVERBST_EN_MSK))) {
        /* Establish delayed cleanup BEFORE the potentially ambiguous write.
         * Later recipe failure must not orphan disabled anti-reverse control. */
        s->reverbst_due_us=s->io.now_us(s->io.context)+(uint64_t)P(REVERBST_DELAY_ON)*1000;
        s->reverbst_pending=1;
    }
    if(!s->io.write(s->io.context,f.reg,expected))return BKY_PATH_IO;
    if(pulse){s->kicks++;return BKY_PATH_OK;} /* self-clearing WDT strobe */
    if(!rd(s,f.reg,&after))return BKY_PATH_IO;
    if((after&f.mask)!=(expected&f.mask))return BKY_PATH_VERIFY;
    s->verified++;return BKY_PATH_OK;
}
static enum bky_path_result run(struct bky_main_path *s,enum bky_path_recipe recipe,
    enum bky_path_phase phase,unsigned battery_mv)
{
    struct bky_path_plan plan;
    if(!bky_main_path_plan(recipe,s->mode,&s->board,battery_mv,&plan))return BKY_PATH_ARGUMENT;
    for(unsigned i=0;i<plan.count;i++) {
        if(!s->io.approve(s->io.context,phase,s->mode))return BKY_PATH_GUARD;
        const struct bky_path_step *step=&plan.step[i];
        if(step->kind==BKY_PATH_DELAY) {
            /* Short sleeps allow a live independent supervisor to execute.
             * delay_us is an OS wait, not a long DISPATCH_LEVEL stall. */
            unsigned remaining=step->delay_us;
            while(remaining) {
                unsigned delay=remaining>1000?1000:remaining;
                s->io.delay_us(s->io.context,delay);remaining-=delay;
                if(!s->io.approve(s->io.context,phase,s->mode))return BKY_PATH_GUARD;
            }
        } else {
            enum bky_path_result r=field(s,step->field,step->kind==BKY_PATH_KICK);
            if(r!=BKY_PATH_OK)return r;
        }
    }
    return BKY_PATH_OK;
}
static enum bky_path_result switches_off(struct bky_main_path *s)
{
    const struct bky_hi6526_field fields[]={
        {P(CHG_ENABLE_REG),P(CHG_EN_MSK),0,0},{P(LVC_CHG_EN_REG),P(LVC_CHG_EN_MASK),0,0},
        {P(SC_CHG_EN_REG),P(SC_CHG_EN_MASK),0,0},{P(LVC_CHG_MODE_REG),P(LVC_CHG_MODE_MASK),0,0},
        {P(SC_CHG_MODE_REG),P(SC_CHG_MODE_MASK),0,0},
        {P(SC_CHG_MODE_FLAG_REG),P(SC_CHG_MODE_FLAG_MASK)|P(LVC_CHG_MODE_FLAG_MASK),0,0}};
    for(unsigned i=0;i<sizeof(fields)/sizeof(fields[0]);i++) {
        uint8_t v;if(!rd(s,fields[i].reg,&v))return BKY_PATH_IO;
        if(v&fields[i].mask)return BKY_PATH_VERIFY;
    }
    return BKY_PATH_OK;
}
static enum bky_path_result operational(struct bky_main_path *s,int active)
{
    const uint16_t regs[]={0xfb,0xfe,0x297,0xf0,P(CHG_OTG_CFG_REG_0),0xed,0x294,0xfd,0xfc,0xf1,0xf2,0x2a5,0x2a6};
    const uint8_t masks[]={1,1,1,0x80,0x80,7,0xc0,1,1,0x11,0x20,0xc0,0x18};
    uint8_t expected[]={0,1,1,0,0,6,0,0,0,0,0,0x80,0};
    if(active) {
        if(s->mode==BKY_MAIN_LVC){expected[6]=0x80;expected[7]=1;expected[9]=1;}
        else {expected[6]=0x40;expected[8]=1;expected[10]=0x20;}
    }
    for(unsigned i=0;i<sizeof(regs)/sizeof(regs[0]);i++) {
        uint8_t actual;if(!rd(s,regs[i],&actual))return BKY_PATH_IO;
        if((actual&masks[i])!=expected[i])return BKY_PATH_VERIFY;
    }
    return BKY_PATH_OK;
}
static enum bky_path_result configured_values(struct bky_main_path *s)
{
    struct bky_path_plan p;
    if(!bky_main_path_plan(BKY_PATH_CONFIGURE,s->mode,&s->board,0,&p))return BKY_PATH_ARGUMENT;
    for(unsigned i=0;i<p.count;i++)if(p.step[i].kind==BKY_PATH_FIELD) {
        struct bky_hi6526_field f=p.step[i].field;
        uint8_t expected=(uint8_t)(f.value<<f.shift);
        for(unsigned j=i+1;j<p.count;j++)if(p.step[j].kind==BKY_PATH_FIELD && p.step[j].field.reg==f.reg) {
            struct bky_hi6526_field later=p.step[j].field;
            expected=(uint8_t)((expected&~later.mask)|(later.value<<later.shift));
        }
        uint8_t actual;if(!rd(s,f.reg,&actual))return BKY_PATH_IO;
        if((actual&f.mask)!=(expected&f.mask))return BKY_PATH_VERIFY;
    }
    return BKY_PATH_OK;
}
int bky_main_path_init(struct bky_main_path *s,const struct bky_main_path_io *io,const struct bky_main_board *b)
{
    struct bky_path_plan plan;
    if(!s || !io || !io->claim || !io->release || !io->read || !io->write || !io->now_us ||
       !io->delay_us || !io->approve || !io->stop_aux || !io->source_5v || !io->sample ||
       !bky_main_path_plan(BKY_PATH_CONFIGURE,BKY_MAIN_SC,b,4000,&plan))return 0;
    *s=(struct bky_main_path){.io=*io,.board=*b};return 1;
}
enum bky_path_result bky_main_path_claim(struct bky_main_path *s)
{
    if(!s || !s->io.claim)return BKY_PATH_ARGUMENT;
    if(s->owned || s->latched)return BKY_PATH_STATE;
    if(!s->io.claim(s->io.context))return BKY_PATH_BUSY;
    uint8_t data[6];enum bky_path_result r=BKY_PATH_OK;
    for(unsigned i=0;i<6;i++)if(!rd(s,(uint16_t)(0x2c9+i),&data[i])){r=BKY_PATH_IO;break;}
    if(r==BKY_PATH_OK && (data[0]!=0x36 || data[1]!=0x35 || data[2]!=0x32 || data[3]!=0x36 ||
        (data[4]|((unsigned)data[5]<<8))!=P(CHIP_VERSION_V510)))r=BKY_PATH_IDENTITY;
    if(r==BKY_PATH_OK) {
        uint8_t buck,hiz,batfet,otg,otg_mode,wd,flags,lvc,sc,enable,enable2;
        if(!rd(s,0xfb,&buck) || !rd(s,0xfe,&hiz) || !rd(s,0x297,&batfet) || !rd(s,0xf0,&otg) ||
           !rd(s,P(CHG_OTG_CFG_REG_0),&otg_mode) || !rd(s,0xed,&wd) || !rd(s,0x294,&flags) ||
           !rd(s,0xfd,&lvc) || !rd(s,0xfc,&sc) || !rd(s,0xf1,&enable) || !rd(s,0xf2,&enable2))r=BKY_PATH_IO;
        else if(!(buck&1) || (hiz&1) || !(batfet&1) || (otg&0x80) || (otg_mode&0x80) ||
                (wd&7) || (flags&0xc0) || (lvc&1) || (sc&1) || (enable&1) || (enable2&0x20))r=BKY_PATH_BUSY;
    }
    if(r!=BKY_PATH_OK){s->io.release(s->io.context);return r;}
    s->owned=1;return BKY_PATH_OK;
}
enum bky_path_result bky_main_path_stop(struct bky_main_path *s)
{
    if(!s || !s->owned)return BKY_PATH_STATE;
    s->off_verified=0;s->aux_off_verified=(uint8_t)!!s->io.stop_aux(s->io.context);
    enum bky_path_result first=s->aux_off_verified?BKY_PATH_OK:BKY_PATH_GUARD;
    struct bky_path_plan plan;
    enum bky_main_mode mode=s->mode==BKY_MAIN_NONE?BKY_MAIN_SC:s->mode;
    if(!bky_main_path_plan(BKY_PATH_STOP,mode,&s->board,0,&plan))return BKY_PATH_ARGUMENT;
    /* Failure of one switch write MUST NOT skip the other switches. */
    for(unsigned i=0;i<plan.count;i++) {
        enum bky_path_result r=field(s,plan.step[i].field,0);
        if(first==BKY_PATH_OK && r!=BKY_PATH_OK)first=r;
    }
    enum bky_path_result final=switches_off(s);
    if(final==BKY_PATH_OK && s->aux_off_verified){s->off_verified=1;s->may_be_on=0;}
    if(first==BKY_PATH_OK)first=final;
    if(first!=BKY_PATH_OK)s->latched=1;
    s->stop_error=first;return first;
}
static enum bky_path_result fail(struct bky_main_path *s,enum bky_path_result r)
{
    s->latched=1;s->last_error=r;
    if(s->touched)(void)bky_main_path_stop(s);
    return r;
}
enum bky_path_result bky_main_path_prepare(struct bky_main_path *s,enum bky_main_mode mode)
{
    if(!s || !s->owned || s->touched || s->latched)return BKY_PATH_STATE;
    if(mode!=BKY_MAIN_SC && mode!=BKY_MAIN_LVC)return BKY_PATH_ARGUMENT;
    s->mode=mode;
    if(!s->io.approve(s->io.context,BKY_PHASE_PREPARE,mode))return fail(s,BKY_PATH_GUARD);
    if(!s->io.stop_aux(s->io.context))return fail(s,BKY_PATH_GUARD);
    enum bky_path_result r=run(s,BKY_PATH_PREPARE,BKY_PHASE_PREPARE,0);
    if(r!=BKY_PATH_OK)return fail(s,r);
    s->prepared=1;s->off_verified=1;s->aux_off_verified=1;return BKY_PATH_OK;
}
enum bky_path_result bky_main_path_configure(struct bky_main_path *s)
{
    if(!s || !s->owned || !s->prepared || s->configured || s->latched || s->may_be_on)return BKY_PATH_STATE;
    enum bky_path_result r=run(s,BKY_PATH_CONFIGURE,BKY_PHASE_CONFIGURE,0);
    if(r!=BKY_PATH_OK)return fail(s,r);
    s->configured=1;return BKY_PATH_OK;
}
enum bky_path_result bky_main_path_enable(struct bky_main_path *s)
{
    if(!s || !s->owned || !s->configured || s->latched || s->may_be_on)return BKY_PATH_STATE;
    if(!s->io.approve(s->io.context,BKY_PHASE_ENABLE,s->mode))return fail(s,BKY_PATH_GUARD);
    enum bky_path_result r=operational(s,0);
    if(r==BKY_PATH_OK)r=configured_values(s);
    if(r!=BKY_PATH_OK)return fail(s,r);
    /* Ambiguous completion starts at the FIRST mode write, not only after
     * the last enable ACK. No cached state is accepted as ON/OFF readback. */
    s->may_be_on=1;s->off_verified=0;
    r=run(s,BKY_PATH_ENABLE,BKY_PHASE_ENABLE,0);
    if(r==BKY_PATH_OK)r=run(s,BKY_PATH_AFTER_ENABLE,BKY_PHASE_ENABLE,0);
    if(r!=BKY_PATH_OK)return fail(s,r);
    s->last_ucp_us=s->io.now_us(s->io.context);s->last_sample_us=0;s->ucp_started=0;s->ucp_count=0;
    return BKY_PATH_OK;
}
static int valid_sample(const struct bky_path_sample *r,uint64_t now)
{
    return r->valid && r->started_us && r->completed_us>=r->started_us && r->completed_us<=now &&
        now-r->completed_us<=50000 && r->battery_mv>=3000 && r->battery_mv<=4600;
}
enum bky_path_result bky_main_path_service(struct bky_main_path *s)
{
    if(!s || !s->owned || !s->may_be_on || s->latched)return BKY_PATH_STATE;
    if(!s->io.approve(s->io.context,BKY_PHASE_ACTIVE,s->mode))return fail(s,BKY_PATH_GUARD);
    enum bky_path_result r=operational(s,1);if(r!=BKY_PATH_OK)return fail(s,r);
    struct bky_path_sample sample;uint64_t now=s->io.now_us(s->io.context);
    if(!s->io.sample(s->io.context,&sample))return fail(s,BKY_PATH_IO);
    now=s->io.now_us(s->io.context);
    /* Local integration bounds: sample age<=50ms and service gap<=100ms.
     * These are explicit conservative port guards, not vendor DT constants. */
    if(!valid_sample(&sample,now) || sample.completed_us<=s->last_sample_us || now<s->last_ucp_us ||
       now-s->last_ucp_us>100000)return fail(s,BKY_PATH_STALE);
    s->last_sample_us=sample.completed_us;
    /* Native20ms UCP schedule: duplicate or faster reports must never turn
     * a single conversion into five independent low-current observations. */
    if(now-s->last_ucp_us>=P(IBUS_ABNORMAL_TIME)*1000U) {
        s->last_ucp_us=now;
        if(sample.input_ma>P(IBUS_OCP_START_VAL))s->ucp_started=1;
        if(s->ucp_started && sample.input_ma<P(IBUS_ABNORMAL_VAL))s->ucp_count++;else s->ucp_count=0;
        if(s->ucp_count>=P(IBUS_ABNORMAL_CNT))return fail(s,BKY_PATH_UCP);
    }
    struct bky_hi6526_field f={P(V510_WATCHDOG_SOFT_RST_REG),P(WD_RST_N_MSK),P(WATCHDOG_TIMER_SHIFT),1};
    r=field(s,f,1);if(r!=BKY_PATH_OK)return fail(s,r);
    return BKY_PATH_OK;
}
enum bky_path_result bky_main_path_recover(struct bky_main_path *s)
{
    if(!s || !s->owned || !s->touched || s->reverbst_pending || s->buck_recovered)return BKY_PATH_STATE;
    enum bky_path_result r=bky_main_path_stop(s);if(r!=BKY_PATH_OK)return fail(s,r);
    if(!s->io.approve(s->io.context,BKY_PHASE_RECOVER,s->mode))return fail(s,BKY_PATH_GUARD);
    if(!s->io.source_5v(s->io.context))return fail(s,BKY_PATH_IO);
    uint64_t rollback_completed=s->io.now_us(s->io.context);struct bky_path_sample sample;
    if(!s->io.sample(s->io.context,&sample))return fail(s,BKY_PATH_IO);
    uint64_t now=s->io.now_us(s->io.context);
    if(!valid_sample(&sample,now) || sample.started_us<rollback_completed || sample.vbus_mv<4500 ||
       sample.vbus_mv>5500 || sample.vusb_mv<4500 || sample.vusb_mv>5500)return fail(s,BKY_PATH_STALE);
    if(!s->io.stop_aux(s->io.context))return fail(s,BKY_PATH_GUARD);
    r=run(s,BKY_PATH_RECOVER_BUCK,BKY_PHASE_RECOVER,sample.battery_mv);
    if(r!=BKY_PATH_OK)return fail(s,r);
    /* Native delayed work reenables anti-reverse after1000ms. Ownership
     * must outlive it, even if the original charge session already failed. */
    s->recovery_configured=1;return BKY_PATH_PENDING;
}
enum bky_path_result bky_main_path_recovery_step(struct bky_main_path *s)
{
    if(!s || !s->owned || !s->reverbst_pending)return BKY_PATH_STATE;
    if(s->io.now_us(s->io.context)<s->reverbst_due_us)return BKY_PATH_PENDING;
    struct bky_hi6526_field f={P(CHG_ANTI_REVERBST_REG),P(CHG_ANTI_REVERBST_EN_MSK),P(CHG_ANTI_REVERBST_EN_SHIFT),1};
    enum bky_path_result r=field(s,f,0);
    if(r!=BKY_PATH_OK){s->last_error=r;return r;} /* retain pending responsibility */
    s->reverbst_pending=0;
    if(!s->recovery_configured)return BKY_PATH_STATE; /* protection restored, full BUCK recipe still incomplete */
    r=switches_off(s);uint8_t buck,hiz;
    if(r!=BKY_PATH_OK || !rd(s,0xfb,&buck) || !rd(s,0xfe,&hiz))return fail(s,r==BKY_PATH_OK?BKY_PATH_IO:r);
    if(!(buck&1) || (hiz&1))return fail(s,BKY_PATH_VERIFY);
    s->buck_recovered=1;s->prepared=0;s->configured=0;s->off_verified=1;s->may_be_on=0;
    return BKY_PATH_OK;
}
enum bky_path_result bky_main_path_release(struct bky_main_path *s)
{
    if(!s || !s->owned)return BKY_PATH_STATE;
    if(s->touched) {
        if(!s->off_verified || !s->buck_recovered || s->reverbst_pending)return BKY_PATH_STATE;
        enum bky_path_result r=bky_main_path_stop(s);if(r!=BKY_PATH_OK)return r;
        struct bky_hi6526_field f={P(V510_WATCHDOG_CTRL_REG),P(WATCHDOG_TIMER_MSK),P(WATCHDOG_TIMER_SHIFT),0};
        r=field(s,f,0);if(r!=BKY_PATH_OK)return fail(s,r);
    }
    s->io.release(s->io.context);s->owned=0;return BKY_PATH_OK;
}
