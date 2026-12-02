/* SPDX-License-Identifier: GPL-2.0-only */
/* Narrow normal-charge port of native HI6526 V510 chip_init + monitor. This
 * intentionally does not cold-start an uninitialized BUCK or reapply its
 * analog/common tables to a running power path. See charging audit matrix. */
#include "charge-session.h"
#include "charge-native-data.h"

static int read_byte(struct bky_charge_session*s,const struct bky_charge_io*io,
    uint16_t reg,uint8_t*out)
{
    s->last_reg=reg;
    if(!io->read(io->context,reg,out)) {s->reason=BKY_CHARGE_IO;return 0;}
    s->actual=*out;return 1;
}
static int field(struct bky_charge_session*s,const struct bky_charge_io*io,
    uint16_t reg,uint8_t mask,unsigned shift,unsigned value)
{
    uint8_t before=0,after=0;
    if(!mask || (mask&~bky_charge_write_mask(reg)) || shift>7 ||
       ((value<<shift)&~(unsigned)mask)) {s->reason=BKY_CHARGE_VERIFY;return 0;}
    if(!read_byte(s,io,reg,&before))return 0;
    uint8_t expected=(uint8_t)((before&~mask)|((value<<shift)&mask));
    s->expected=expected;s->last_reg=reg;
    if(before!=expected) {
        s->writes++;
        if(!io->write(io->context,reg,expected)) {s->reason=BKY_CHARGE_IO;return 0;}
    }
    if(!read_byte(s,io,reg,&after))return 0;
    if(after!=expected) {s->reason=BKY_CHARGE_VERIFY;return 0;}
    s->verified++;return 1;
}
static int kick(struct bky_charge_session*s,const struct bky_charge_io*io)
{
    uint8_t value;
    if(!read_byte(s,io,BKY_NATIVE_V510_WATCHDOG_SOFT_RST_REG,&value))return 0;
    s->writes++;s->last_reg=BKY_NATIVE_V510_WATCHDOG_SOFT_RST_REG;
    /* Kick is self-clearing; do not assert the pulse reads back as one. */
    if(!io->write(io->context,s->last_reg,(uint8_t)(value|1))) {
        s->reason=BKY_CHARGE_IO;return 0;
    }
    s->kicks++;return 1;
}
int bky_charge_session_stop(struct bky_charge_session*s,const struct bky_charge_io*io,
    enum bky_charge_reason reason)
{
    if(!s || !io || !io->read || !io->write || !io->now_us)return 0;
    s->reason=reason;s->latched=1;
    /* Unknown completion stays explicitly unverified; do not report charge
     * off after a transport failure. Never disable BUCK/BATFET to stop charge. */
    s->off_verified=(uint8_t)field(s,io,0xf1,0x10,4,0);
    if(!s->off_verified)return 0;
    s->active=0;
    /* Relinquish our watchdog ONLY after charge-off is verified. Its inherited
     * timer was required to be zero. Never remove an active charger's watchdog. */
    if(s->watchdog_owned) {
        if(!field(s,io,0xed,7,0,0))return 0;
        s->watchdog_owned=0;
    }
    s->reason=reason;return 1;
}
static enum bky_charge_reason sample_reason(const struct bky_charge_reading*r,uint64_t now)
{
    uint64_t max_age=r && r->max_age_us ? r->max_age_us : 3000000;
    if(max_age>10000000) return BKY_CHARGE_INVALID_SAMPLE;
    if(!r || !r->valid || !r->completed_us || now<r->completed_us ||
       now-r->completed_us>max_age)return BKY_CHARGE_INVALID_SAMPLE;
    /* Narrow first-test envelope within the DT's native 12..43C normal band.
     * Stop well before CV/full, so this is not an unvalidated full-charge loop. */
    if(r->temperature_decic<150 || r->temperature_decic>=400)return BKY_CHARGE_TEMPERATURE;
    if(r->battery_mv<3000 || r->battery_mv>=4250 || r->gauge_mv<3000 ||
       r->gauge_mv>=4250 || r->ibat_ma>1000 || r->rate_ua>800000 ||
       r->rate_ua < -4000000)return BKY_CHARGE_VOLTAGE;
    unsigned difference=r->battery_mv>r->gauge_mv?r->battery_mv-r->gauge_mv:r->gauge_mv-r->battery_mv;
    if(difference>150)return BKY_CHARGE_VOLTAGE;
    if(r->vbus_mv<4500 || r->vbus_mv>5500 || r->vusb_mv<4500 || r->vusb_mv>5500)
        return BKY_CHARGE_SOURCE;
    return BKY_CHARGE_ACTIVE;
}
static int hardware_guard(struct bky_charge_session*s,const struct bky_charge_io*io)
{
    uint8_t v=0;
    if(!read_byte(s,io,0x1e,&s->power_status) || !read_byte(s,io,0x1d,&s->cc_status))return 0;
    /* Native TCPC fields: sinking + VBUS present, no sourcing/init. Bit7
     * reports DebugAccessoryConnected, not a power fault. Native hw_pd.c
     * handles ATTACHED_DBGACC_SNK as START_SINK with default USB current;
     * it must not veto this 475mA test when all sink/VBUS guards pass.
     * Only observe, never change CC/PD, role, interrupt masks or negotiation. */
    if((s->power_status&0x55)!=5 || (s->cc_status&0x20) || !(s->cc_status&0x0f)) {
        s->reason=BKY_CHARGE_SOURCE;return 0;
    }
    static const struct {uint16_t reg;uint8_t mask,value;} expected[]={
        {0xfb,1,1},{0xfe,1,0},{0x297,1,1},{0xf0,0x80,0},
        {0xfc,1,0},{0xfd,1,0},{0x2ea,1,1},{0xf4,1,0},
        {0x1f,0x37,0},{0x28b,2,0}
    };
    for(unsigned i=0;i<sizeof(expected)/sizeof(expected[0]);i++) {
        if(!read_byte(s,io,expected[i].reg,&v))return 0;
        if((v&expected[i].mask)!=expected[i].value) {s->reason=BKY_CHARGE_OWNER;return 0;}
    }
    /* V510 STATUS addresses (not W1C FLAGs). No IRQ/protection clearing. */
    static const uint8_t fault_mask[]={0x72,0x7c,0x1f,0xff,0xff,0x01,0xee,0x3b};
    for(unsigned i=0;i<8;i++) {
        if(!read_byte(s,io,(uint16_t)(0x1d2+i),&s->faults[i]))return 0;
        if(s->faults[i]&fault_mask[i]) {s->reason=BKY_CHARGE_FAULT;return 0;}
    }
    return 1;
}
static const struct bky_hi6526_field Settings[]={
        {0x2b9,1,0,0},{0x2d6,1,0,1},{0x2d7,0xf0,4,6},
        {0x2a5,0xc0,6,0},{0x2a6,0x18,3,0},{0x2a4,0x0c,2,0},
        {0x289,0x30,4,0},{0x283,3,0,3},
        {0x285,0x0c,2,1},{0x285,3,0,0},
        {0x284,0xe0,5,1},{0x288,7,0,3}
    };

static int configure(struct bky_charge_session*s,const struct bky_charge_io*io,
    const struct bky_charge_reading*r)
{
    uint8_t timer=0;
    if(!read_byte(s,io,0xed,&timer))return 0;
    if(timer&7) {s->reason=BKY_CHARGE_OWNER;return 0;}
    /* Keep the inherited working BUCK, BATFET, OTG and termination enable.
     * Masked normal-charge settings below match native 5V chip_init. 1k sense
     * takes native default selector0; do NOT apply the 10k OCP-max workaround.
     * SOC DPM-auto is bit0: the native MSK macro incorrectly uses SEL_SHIFT4. */
    for(unsigned i=0;i<sizeof(Settings)/sizeof(Settings[0]);i++)
        if(!field(s,io,Settings[i].reg,Settings[i].mask,Settings[i].shift,Settings[i].value))return 0;
    struct bky_hi6526_input_context input={5000,0,0,0};
    struct bky_hi6526_field f[5];
    if(!bky_hi6526_v510_input(475,&input,&f[0]) ||
       !bky_hi6526_v510_charge(500,r->battery_mv,0,0,&f[1]) ||
       !bky_hi6526_v510_voltage(4400,&f[2]) ||
       !bky_hi6526_v510_termination(320,&f[3]) ||
       !bky_hi6526_v510_watchdog(40,&f[4])) {s->reason=BKY_CHARGE_VERIFY;return 0;}
    for(unsigned i=0;i<4;i++)if(!field(s,io,f[i].reg,f[i].mask,f[i].shift,f[i].value))return 0;
    if(!kick(s,io))return 0;
    /* Set ownership BEFORE attempting the timer write: completion may be lost. */
    s->watchdog_owned=1;
    return field(s,io,f[4].reg,f[4].mask,f[4].shift,f[4].value);
}
int bky_charge_session_step(struct bky_charge_session*s,const struct bky_charge_io*io,
    const struct bky_charge_reading*r)
{
    if(!s || !io || !io->read || !io->write || !io->now_us || !r)return 0;
    if(s->latched)return 0; /* One attempt per true D0 entry, no retry/reset. */
    uint64_t now=io->now_us(io->context);
    enum bky_charge_reason reason=sample_reason(r,now);
    s->last=*r;s->polls++;
    if(s->active && (now<s->last_service_us || now-s->last_service_us>10000000))reason=BKY_CHARGE_DEADLINE;
    if(s->active && (now<s->started_us || now-s->started_us>=180000000))reason=BKY_CHARGE_COMPLETE;
    if(reason!=BKY_CHARGE_ACTIVE) {
        if(!s->attempted) {s->reason=reason;return 0;}
        return bky_charge_session_stop(s,io,reason);
    }
    if(!hardware_guard(s,io)) {
        if(!s->attempted)return 0;
        reason=s->reason;return bky_charge_session_stop(s,io,reason);
    }
    if(!s->attempted) {
        uint8_t inherited;
        if(!read_byte(s,io,0xf1,&inherited))return 0;
        if(inherited&0x10) {s->reason=BKY_CHARGE_OWNER;s->latched=1;return 0;}
        s->attempted=1;
        if(!field(s,io,0xf1,0x10,4,0) || !configure(s,io,r) || !hardware_guard(s,io))goto failed;
        if(sample_reason(r,io->now_us(io->context))!=BKY_CHARGE_ACTIVE) {
            s->reason=BKY_CHARGE_INVALID_SAMPLE;goto failed;
        }
        /* An enable write may reach the chip even if completion is lost.
         * Mark potentially active before issuing it; clear only on verified off. */
        s->active=1;s->off_verified=0;s->started_us=io->now_us(io->context);s->first=*r;
        if(!field(s,io,0xf1,0x10,4,1))goto failed;
    } else {
        /* Verify the programmed ceilings/protections each monitor pass before
         * extending the watchdog. Detect another writer without retaking it. */
        struct bky_hi6526_input_context input={5000,0,0,0};struct bky_hi6526_field f[4];
        if(!bky_hi6526_v510_input(475,&input,&f[0]) ||
           !bky_hi6526_v510_voltage(4400,&f[1]) ||
           !bky_hi6526_v510_charge(500,s->first.battery_mv,0,0,&f[2]) ||
           !bky_hi6526_v510_watchdog(40,&f[3])) {s->reason=BKY_CHARGE_VERIFY;goto failed;}
        for(unsigned i=0;i<4;i++) {
            uint8_t value;
            if(!read_byte(s,io,f[i].reg,&value))goto failed;
            if((value&f[i].mask)!=(f[i].value<<f[i].shift)) {s->reason=BKY_CHARGE_VERIFY;goto failed;}
        }
        for(unsigned i=0;i<sizeof(Settings)/sizeof(Settings[0]);i++) {
            uint8_t value;
            if(!read_byte(s,io,Settings[i].reg,&value))goto failed;
            if((value&Settings[i].mask)!=(Settings[i].value<<Settings[i].shift)) {
                s->reason=BKY_CHARGE_VERIFY;goto failed;
            }
        }
        uint8_t term;
        if(!read_byte(s,io,0x288,&term))goto failed;
        if((term&0xc0)!=0xc0) {s->reason=BKY_CHARGE_VERIFY;goto failed;}
        uint8_t enabled;
        if(!read_byte(s,io,0xf1,&enabled))goto failed;
        if(!(enabled&0x10)) {s->reason=BKY_CHARGE_VERIFY;goto failed;}
        if(!kick(s,io))goto failed;
    }
    s->last_service_us=io->now_us(io->context);s->reason=BKY_CHARGE_ACTIVE;return 1;
failed:
    reason=s->reason;return bky_charge_session_stop(s,io,reason);
}
