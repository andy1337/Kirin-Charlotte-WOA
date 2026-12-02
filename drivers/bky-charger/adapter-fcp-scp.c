/* SPDX-License-Identifier: GPL-2.0-only */
/* Port of Huawei adapter_protocol_{fcp,scp}.c register/scaling operations.
 * No hardware ownership, no automatic activation, no replacement auth result.
 * Output structures commit only after complete successful reads. */
#include "adapter-fcp-scp.h"
#include "adapter-native.h"
#define F(n) BKY_HWFCP_##n
#define S(n) BKY_HWSCP_##n
static int valid(const struct bky_adapter_io *io)
{return io && io->read && io->write && io->service;}
static int readreg(const struct bky_adapter_io *io,unsigned reg,uint8_t *v,size_t n)
{return io->service(io->context)>0 && io->read(io->context,(uint8_t)reg,v,n)>0 && io->service(io->context)>0;}
static int writereg(const struct bky_adapter_io *io,unsigned reg,const uint8_t *v,size_t n)
{return io->service(io->context)>0 && io->write(io->context,(uint8_t)reg,v,n)>0 && io->service(io->context)>0;}
static unsigned be16(const uint8_t *b) {return ((unsigned)b[0]<<8)|b[1];}
static void erase(void *buffer,size_t size)
{volatile uint8_t *p=buffer;while(size--)*p++=0;}
static enum bky_adapter_result checked(const struct bky_adapter_io *io,unsigned reg,const uint8_t *v,size_t n)
{
    uint8_t b[4];
    if(n>sizeof(b))return BKY_ADAPTER_ARGUMENT;
    if(!writereg(io,reg,v,n) || !readreg(io,reg,b,n))return BKY_ADAPTER_IO;
    for(size_t i=0;i<n;i++)if(b[i]!=v[i])return BKY_ADAPTER_VERIFY;
    return BKY_ADAPTER_OK;
}
static enum bky_adapter_result field(const struct bky_adapter_io *io,unsigned reg,unsigned mask,unsigned value)
{
    uint8_t v;if(!readreg(io,reg,&v,1))return BKY_ADAPTER_IO;
    v=(uint8_t)((v&~mask)|(value&mask));return checked(io,reg,&v,1);
}
unsigned bky_scp_decode_decimal(uint8_t value)
{
    const unsigned powers[]={1,10,100,1000};
    return (value&S(VOUT_B_MASK))*powers[(value&S(VOUT_A_MASK))>>S(VOUT_A_SHIFT)];
}
unsigned bky_scp_decode_power_mw(uint8_t value,uint8_t extension)
{
    unsigned w=((value&S(POWER_B_MASK))*((value&S(POWER_A_MASK))?10U:1U))/10;
    if(w>=S(MAX_POWER_EXTEND_TH))w+=extension;
    return w*1000;
}
unsigned bky_scp_drop_current(unsigned ma,uint8_t status)
{
    unsigned ratio=(status&S(SSTS_DPARTO_MASK))>>S(SSTS_DPARTO_SHIFT);
    return (status&S(SSTS_DROP_MASK)) && ratio?(unsigned)((uint64_t)ma*ratio/S(DROP_FACTOR)):ma;
}
enum bky_adapter_result bky_fcp_capabilities(const struct bky_adapter_io *io,struct bky_fcp_caps *out)
{
    if(!valid(io) || !out)return BKY_ADAPTER_ARGUMENT;
    struct bky_fcp_caps c={0};uint8_t count,power,v;
    if(!readreg(io,F(ID_OUT0),&c.vendor_id,1) || !readreg(io,F(DISCRETE_CAPABILOTIES0),&count,1) ||
       !readreg(io,F(MAX_PWR),&power,1))return BKY_ADAPTER_IO;
    if(count>F(CAPABILOTIES_5V_9V_12V) || !power)return BKY_ADAPTER_CAPABILITY;
    c.count=(uint8_t)(count+1);c.power_mw=power*F(MAX_PWR_STEP);
    for(unsigned i=0;i<c.count;i++) {
        if(!readreg(io,F(OUTPUT_V0)+i,&v,1))return BKY_ADAPTER_IO;
        c.voltage_mv[i]=v*F(OUTPUT_V_STEP);
        if(c.voltage_mv[i]<4500 || c.voltage_mv[i]>12000 || (i && c.voltage_mv[i]<=c.voltage_mv[i-1]))
            return BKY_ADAPTER_CAPABILITY;
    }
    if(c.voltage_mv[0]!=5000)return BKY_ADAPTER_CAPABILITY;
    c.valid=1;*out=c;return BKY_ADAPTER_OK;
}
enum bky_adapter_result bky_fcp_voltage(const struct bky_adapter_io *io,const struct bky_fcp_caps *c,unsigned mv)
{
    if(!valid(io) || !c || !c->valid || !c->count || c->count>3)return BKY_ADAPTER_ARGUMENT;
    unsigned i;for(i=0;i<c->count;i++)if(c->voltage_mv[i]==mv)break;
    if(i==c->count || mv%F(VOUT_STEP) || mv/F(VOUT_STEP)>255)return BKY_ADAPTER_CAPABILITY;
    uint8_t v=(uint8_t)(mv/F(VOUT_STEP));
    enum bky_adapter_result r=checked(io,F(VOUT_CONFIG),&v,1);if(r!=BKY_ADAPTER_OK)return r;
    v=F(VOUT_CONFIG_ENABLE);
    /* Output-control can be self-clearing: measured VBUS confirms completion. */
    return writereg(io,F(OUTPUT_CONTROL),&v,1)?BKY_ADAPTER_OK:BKY_ADAPTER_IO;
}
enum bky_adapter_result bky_fcp_status(const struct bky_adapter_io *io,uint8_t *out)
{
    uint8_t v;if(!valid(io) || !out)return BKY_ADAPTER_ARGUMENT;
    if(!readreg(io,F(ADAPTER_STATUS),&v,1))return BKY_ADAPTER_IO;
    *out=v;return BKY_ADAPTER_OK;
}
enum bky_adapter_result bky_scp_capabilities(const struct bky_adapter_io *io,struct bky_scp_caps *out)
{
    if(!valid(io) || !out)return BKY_ADAPTER_ARGUMENT;
    struct bky_scp_caps c={0};uint8_t type,id[14],limits[14],drop;
    if(io->service(io->context)<=0)return BKY_ADAPTER_CANCELLED;
    int probe=io->read(io->context,S(ADP_TYPE0),&type,1);
    if(io->service(io->context)<=0)return BKY_ADAPTER_CANCELLED;
    if(probe<=0 && probe!=BKY_ADAPTER_READ_NACK)return BKY_ADAPTER_IO;
    if(probe>0 && (type&S(ADP_TYPE0_AB_MASK))) {
        if(type&S(ADP_TYPE0_B_SC_MASK))c.modes|=BKY_SCP_SC;
        if(!(type&S(ADP_TYPE0_B_LVC_MASK)))c.modes|=BKY_SCP_LVC;
    }
    if(!c.modes) {
        uint8_t a,b;
        if(!readreg(io,S(ADP_TYPE1),&a,1) || !readreg(io,S(B_ADP_TYPE),&b,1))return BKY_ADAPTER_IO;
        if(!(a&S(ADP_TYPE1_B_MASK)) || b!=S(B_ADP_TYPE_B_MASK))return BKY_ADAPTER_CAPABILITY;
        c.modes=BKY_SCP_LVC;c.legacy_type=1; /* port/cable bits are unavailable */
    } else {
        c.port=type&S(ADP_TYPE0_PORT_MASK);c.undetachable=!!(type&S(UNDETACH_CABLE));
        if(c.port>S(ADP_PORT_C))return BKY_ADAPTER_CAPABILITY;
    }
    if(!readreg(io,S(B_ADP_TYPE),id,sizeof(id)) || !readreg(io,S(MAX_POWER),limits,sizeof(limits)) ||
       !readreg(io,S(SSTS),&drop,1))return BKY_ADAPTER_IO;
    c.vendor_id=(uint16_t)be16(id+1);c.module_id=(uint16_t)be16(id+3);c.serial=(uint16_t)be16(id+5);
    c.chip_id=id[7];c.hardware=id[8];c.firmware=(uint16_t)be16(id+9);c.adapter_code=id[12];c.factory_id=id[13];
    c.min_mv=bky_scp_decode_decimal(limits[2]);c.max_mv=bky_scp_decode_decimal(limits[3]);
    c.min_ma=bky_scp_decode_decimal(limits[4]);c.max_ma=bky_scp_decode_decimal(limits[5]);
    if(c.max_ma>=S(MAX_IOUT_EXTEND_TH))c.max_ma+=limits[12]*10U;
    c.min_ma=bky_scp_drop_current(c.min_ma,drop);c.max_ma=bky_scp_drop_current(c.max_ma,drop);
    c.max_power_mw=bky_scp_decode_power_mw(limits[0],limits[13]);
    c.current_error_ma=(limits[9]&S(IERR_B_MASK))*((limits[9]&S(IERR_A_MASK))?10U:1U);
    if(!c.min_mv || c.min_mv>c.max_mv || !c.min_ma || c.min_ma>c.max_ma || !c.max_power_mw)
        return BKY_ADAPTER_CAPABILITY;
    c.valid=1;*out=c;return BKY_ADAPTER_OK;
}
enum bky_adapter_result bky_scp_status(const struct bky_adapter_io *io,unsigned mode,struct bky_scp_status *out)
{
    if(!valid(io) || !out || (mode!=BKY_SCP_LVC && mode!=BKY_SCP_SC))return BKY_ADAPTER_ARGUMENT;
    struct bky_scp_status s={0};uint8_t data[12],one;
    if(!readreg(io,S(CTRL_BYTE0),data,sizeof(data)) || !readreg(io,S(ISSET),&one,1))return BKY_ADAPTER_IO;
    s.control[0]=data[0];s.control[1]=data[1];
    for(unsigned i=0;i<3;i++)s.status[i]=data[i+2];
    s.power_drop=data[5];s.inside_c=data[6];s.port_c=data[7];s.leakage=!!(data[2]&S(LEAKAGE_FLAG_MASK));
    if(mode==BKY_SCP_SC)s.voltage_mv=be16(data+8)*S(READ_VOUT_STEP);
    else {uint8_t v;if(!readreg(io,S(SREAD_VOUT),&v,1))return BKY_ADAPTER_IO;
          s.voltage_mv=v*S(SREAD_VOUT_STEP)+S(SREAD_VOUT_OFFSET);}
    /* Production native current getter is the single-byte 0xc9 path. */
    uint8_t current;if(!readreg(io,S(SREAD_IOUT),&current,1))return BKY_ADAPTER_IO;
    s.current_ma=current*S(SREAD_IOUT_STEP);s.current_set_ma=one*S(ISSET_STEP);
    *out=s;return BKY_ADAPTER_OK;
}
enum bky_adapter_result bky_scp_voltage(const struct bky_adapter_io *io,const struct bky_scp_caps *c,unsigned mv)
{
    if(!valid(io) || !c || !c->valid)return BKY_ADAPTER_ARGUMENT;
    if(mv<c->min_mv || mv>c->max_mv || mv>65535)return BKY_ADAPTER_CAPABILITY;
    uint8_t v[2];
    if(mv>S(VSSET_MAX_VOLT)) {v[0]=(uint8_t)(mv>>8);v[1]=(uint8_t)mv;return checked(io,S(VSET_HBYTE),v,2);}
    if(mv<S(VSSET_OFFSET) || (mv-S(VSSET_OFFSET))%S(VSSET_STEP))return BKY_ADAPTER_CAPABILITY;
    v[0]=(uint8_t)((mv-S(VSSET_OFFSET))/S(VSSET_STEP));return checked(io,S(VSSET),v,1);
}
enum bky_adapter_result bky_scp_current(const struct bky_adapter_io *io,const struct bky_scp_caps *c,unsigned ma,unsigned *actual)
{
    if(!valid(io) || !c || !c->valid || !actual)return BKY_ADAPTER_ARGUMENT;
    uint64_t adjusted=(uint64_t)ma+c->current_error_ma;
    if(ma<c->min_ma || ma>c->max_ma || adjusted>c->max_ma || adjusted/S(ISSET_STEP)>255)
        return BKY_ADAPTER_CAPABILITY;
    uint8_t value=(uint8_t)(adjusted/S(ISSET_STEP));
    if((unsigned)value*S(ISSET_STEP)<c->min_ma)return BKY_ADAPTER_CAPABILITY;
    enum bky_adapter_result r=checked(io,S(ISSET),&value,1);
    if(r==BKY_ADAPTER_OK)*actual=value*S(ISSET_STEP);
    return r;
}
enum bky_adapter_result bky_scp_boundaries(const struct bky_adapter_io *io,unsigned mv,unsigned ma)
{
    if(!valid(io) || !mv || mv>65535 || !ma || ma>65535)return BKY_ADAPTER_ARGUMENT;
    uint8_t v[4]={(uint8_t)(mv>>8),(uint8_t)mv,(uint8_t)(ma>>8),(uint8_t)ma};
    return checked(io,S(VSET_BOUNDARY_HBYTE),v,4);
}
enum bky_adapter_result bky_scp_watchdog(const struct bky_adapter_io *io,unsigned ms)
{
    if(!valid(io) || ms%500 || ms/500>S(WATCHDOG_MASK))return BKY_ADAPTER_ARGUMENT;
    return field(io,S(CTRL_BYTE1),S(WATCHDOG_MASK),ms/500);
}
enum bky_adapter_result bky_scp_control(const struct bky_adapter_io *io,int mode,int enable)
{
    if(!valid(io) || mode<0 || mode>1 || enable<0 || enable>1 || (enable && !mode))return BKY_ADAPTER_ARGUMENT;
    return field(io,S(CTRL_BYTE0),S(OUTPUT_MODE_MASK)|S(OUTPUT_EN_MASK),
                 (mode?S(OUTPUT_MODE_MASK):0)|(enable?S(OUTPUT_EN_MASK):0));
}
enum bky_adapter_result bky_scp_usbpd(const struct bky_adapter_io *io,int enable)
{
    if(!valid(io) || enable<0 || enable>1)return BKY_ADAPTER_ARGUMENT;
    /* The adapter register bit is an active-high DISABLE. */
    return field(io,S(USBPD_INFO),S(USBPD_ENABLE_MASK),enable?S(USBPD_ENABLE):S(USBPD_DISABLE));
}
enum bky_adapter_result bky_scp_power_curve(const struct bky_adapter_io *io,struct bky_scp_point *out,size_t size,size_t *count)
{
    if(!valid(io) || !out || !count)return BKY_ADAPTER_ARGUMENT;
    uint8_t n,raw[32];struct bky_scp_point points[16];
    if(!readreg(io,S(POWER_CURVE_NUM),&n,1))return BKY_ADAPTER_IO;
    if(!n || n>16 || n>size)return BKY_ADAPTER_CAPABILITY;
    if(!readreg(io,S(POWER_CURVE_BASE0),raw,(size_t)n*2))return BKY_ADAPTER_IO;
    for(unsigned i=0;i<n;i++) {
        points[i].mv=raw[2*i]*S(PWR_CURVE_VOLT_STEP);points[i].ma=raw[2*i+1]*S(PWR_CURVE_CUR_STEP);
        if(!points[i].mv || !points[i].ma || (i && points[i].mv<=points[i-1].mv))return BKY_ADAPTER_CAPABILITY;
    }
    for(unsigned i=0;i<n;i++)out[i]=points[i];
    *count=n;return BKY_ADAPTER_OK;
}
enum bky_adapter_result bky_scp_authenticate(const struct bky_adapter_io *io,unsigned key)
{
    if(!valid(io) || !key || key>=S(KEY_INDEX_RELEASE))return BKY_ADAPTER_ARGUMENT;
    if(!io->random || !io->verify)return BKY_ADAPTER_AUTH_UNAVAILABLE;
    uint8_t transcript[33]={0},value=(uint8_t)key,info=0;
    enum bky_adapter_result r=BKY_ADAPTER_AUTH_FAILED;
    /* Ownership includes a possibly accepted but unacknowledged key write. */
    if(io->service(io->context)<=0)return BKY_ADAPTER_CANCELLED;
    if(io->write(io->context,S(KEY_INDEX),&value,1)<=0)goto release;
    if(!readreg(io,S(ENCRYPT_INFO),&info,1) || !(info&S(ENCRYPT_ENABLE_MASK)))goto release;
    if(io->random(io->context,transcript,8)<=0 || !writereg(io,S(ENCRYPT_RANDOM_WR_BASE),transcript,8))goto release;
    unsigned attempt;
    for(attempt=0;attempt<3;attempt++) {
        if(!readreg(io,S(ENCRYPT_INFO),&info,1))goto release;
        if(info&S(ENCRYPT_COMPLETED_MASK))break;
    }
    if(attempt==3 || !readreg(io,S(ENCRYPT_RANDOM_RD_BASE),transcript+8,8) ||
       !readreg(io,S(ENCRYPT_HASH_RD_BASE),transcript+16,16))goto release;
    transcript[32]=(uint8_t)key;
    if(io->service(io->context)>0 && io->verify(io->context,transcript,sizeof(transcript))>0 && io->service(io->context)>0)
        r=BKY_ADAPTER_OK;
release:
    /* Teardown must run even after a safety-supervisor veto. The platform
     * transport must permit key release while charging has been stopped. */
    value=S(KEY_INDEX_RELEASE);
    if(io->write(io->context,S(KEY_INDEX),&value,1)<=0)r=BKY_ADAPTER_KEY_RELEASE;
    erase(transcript,sizeof(transcript));return r;
}
