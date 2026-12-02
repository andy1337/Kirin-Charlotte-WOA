/* SPDX-License-Identifier: GPL-2.0-only */
/* Port of hisi_scharger_v600_base.c ACCP detect/transfer/restart. Original
 * register expressions are compiled into accp-native.h; no guessed offsets.
 * A positive HAL result means success (unlike the original Linux 0 convention).
 * This file is not yet wired to the Windows bus or its register allowlist. */
#include "hi6526-accp.h"
#include "accp-native.h"
#define N(x) BKY_ACCP_##x
static int arguments(struct bky_accp*s,const struct bky_accp_io*io)
{return s && io && io->acquire && io->release && io->read && io->write && io->now_us && io->delay_us && io->service;}
static int alive(struct bky_accp*s,const struct bky_accp_io*io)
{
    if(io->now_us(io->context)>=s->deadline_us) {s->result=BKY_ACCP_TIMEOUT;return 0;}
    if(io->service(io->context)<=0) {s->result=BKY_ACCP_CANCELLED;return 0;}
    return 1;
}
static int rd(struct bky_accp*s,const struct bky_accp_io*io,uint16_t reg,uint8_t*out)
{
    if(!alive(s,io))return 0;
    s->last_register=reg;s->reads++;
    if(io->read(io->context,reg,out)<=0) {s->result=BKY_ACCP_IO;return 0;}
    s->last_value=*out;return alive(s,io);
}
static int wr(struct bky_accp*s,const struct bky_accp_io*io,uint16_t reg,uint8_t value)
{
    if(!alive(s,io))return 0;
    s->last_register=reg;s->last_value=value;s->writes++;
    if(io->write(io->context,reg,value)<=0) {s->result=BKY_ACCP_IO;return 0;}
    return alive(s,io);
}
static int field(struct bky_accp*s,const struct bky_accp_io*io,uint16_t reg,uint8_t mask,uint8_t bits)
{
    uint8_t before,after;
    if(!rd(s,io,reg,&before) || !wr(s,io,reg,(uint8_t)((before&~mask)|(bits&mask))) || !rd(s,io,reg,&after))return 0;
    /* sndcmd is a hardware trigger, not a stable configuration bit. */
    if(reg==N(CHG_FCP_CTRL_REG))mask&=(uint8_t)~N(CHG_FCP_SNDCMD_MSK);
    if((after&mask)!=(bits&mask)) {s->result=BKY_ACCP_VERIFY;return 0;}
    return 1;
}
static int delay(struct bky_accp*s,const struct bky_accp_io*io,unsigned us)
{
    if(!alive(s,io))return 0;
    io->delay_us(io->context,us);return alive(s,io);
}
int bky_accp_judge(uint8_t a,uint8_t b,uint8_t c,uint8_t d)
{
    if((a&N(CHG_FCP_NACK)) || (b&(N(CHG_FCP_CRCRX)|N(CHG_FCP_PARRX))) ||
       (c&N(CHG_FCP_TAIL_HAND_FAIL)))return -1;
    if(((a&N(CHG_FCP_CRCPAR)) || (c&N(CHG_FCP_INIT_HAND_FAIL)) ||
        (d&N(CHG_FCP_ENABLE_HAND_FAIL))) && (b&N(CHG_FCP_PROTSTAT)))return -1;
    return ((a&(N(CHG_FCP_ACK)|N(CHG_FCP_CMDCPL)))==(N(CHG_FCP_ACK)|N(CHG_FCP_CMDCPL)))?0:1;
}
static int good(uint8_t status)
{return (status&(N(CHG_FCP_DVC_MSK)|N(CHG_FCP_ATTATCH_MSK)))==N(CHG_FCP_SLAVE_GOOD);}
static int ping(struct bky_accp*s,const struct bky_accp_io*io,unsigned count,unsigned wait_us)
{
    uint8_t value;
    for(unsigned i=0;i<count;i++) {
        if(!rd(s,io,N(CHG_FCP_STATUS_REG),&value))return 0;
        if(good(value))return 1;
        if(!delay(s,io,wait_us))return 0;
    }
    s->result=BKY_ACCP_HANDSHAKE;return 0;
}
static int restart(struct bky_accp*s,const struct bky_accp_io*io)
{
    if(!field(s,io,N(CHG_FCP_CTRL_REG),N(CHG_FCP_EN_MSK),0) || !delay(s,io,10000) ||
       !field(s,io,N(CHG_FCP_CTRL_REG),N(CHG_FCP_EN_MSK),N(CHG_FCP_EN_MSK)))return 0;
    s->restarts++;return ping(s,io,10,10000);
}
enum bky_accp_result bky_accp_detect(struct bky_accp*s,const struct bky_accp_io*io)
{
    uint8_t ctrl,det,value;
    if(!arguments(s,io))return BKY_ACCP_ARGUMENT;
    if(s->owned || s->ready)return s->result=BKY_ACCP_OWNER;
    if(io->acquire(io->context)<=0)return s->result=BKY_ACCP_OWNER;
    s->deadline_us=io->now_us(io->context)+5000000;s->result=BKY_ACCP_OK;
    if(!rd(s,io,N(CHG_FCP_CTRL_REG),&ctrl) || !rd(s,io,N(CHG_FCP_DET_CTRL_REG),&det))goto out;
    if((ctrl&(N(CHG_FCP_EN_MSK)|N(CHG_FCP_SNDCMD_MSK)|N(CHG_FCP_MSTR_RST_MSK))) ||
       (det&(N(CHG_FCP_DET_EN_MSK)|N(CHG_FCP_CMP_EN_MSK)))) {s->result=BKY_ACCP_OWNER;goto out;}
    s->owned=1;s->off_verified=0; /* before any possibly completed write */
    if(!field(s,io,N(CHG_FCP_DET_CTRL_REG),N(CHG_FCP_DET_EN_MSK)|N(CHG_FCP_CMP_EN_MSK),
              N(CHG_FCP_DET_EN_MSK)|N(CHG_FCP_CMP_EN_MSK)))goto out;
    unsigned i;
    for(i=0;i<N(CHG_FCP_DETECT_MAX_COUT);i++) {
        if(!rd(s,io,N(CHG_FCP_SET_STATUS_REG),&value))goto out;
        if(value&N(CHG_FCP_SET_STATUS_MSK))break;
        if(!delay(s,io,N(CHG_FCP_POLL_TIME)*1000))goto out;
    }
    if(i==N(CHG_FCP_DETECT_MAX_COUT)) {s->result=BKY_ACCP_HANDSHAKE;goto out;}
    if(!field(s,io,N(CHG_FCP_CTRL_REG),N(CHG_FCP_EN_MSK),N(CHG_FCP_EN_MSK)) ||
       !ping(s,io,N(CHG_FCP_DETECT_MAX_COUT),N(CHG_FCP_POLL_TIME)*1000))goto out;
    s->ready=1;
out:
    io->release(io->context);return s->result;
}
static int complete(struct bky_accp*s,const struct bky_accp_io*io)
{
    static const uint16_t regs[]={N(CHG_FCP_ISR1_REG),N(CHG_FCP_ISR2_REG),N(CHG_FCP_IRQ3_REG),N(CHG_FCP_IRQ4_REG)};
    for(unsigned i=0;i<N(FCP_ACK_RETRY_CYCLE);i++) {
        if(!delay(s,io,13000))return 0;
        for(unsigned j=0;j<4;j++)if(!rd(s,io,regs[j],s->isr+j))return 0;
        int judge=bky_accp_judge(s->isr[0],s->isr[1],s->isr[2],s->isr[3]);
        if(judge==0)return 1;
        if(judge<0) {
            s->result=(s->isr[0]&N(CHG_FCP_NACK))?BKY_ACCP_NACK:BKY_ACCP_CHECKSUM;return 0;
        }
    }
    s->result=BKY_ACCP_TIMEOUT;return 0;
}
static int command(struct bky_accp*s,const struct bky_accp_io*io,unsigned reg,
    uint8_t*data,unsigned count,int write)
{
    uint8_t stale;
    for(unsigned i=0;i<2;i++) {
        uint16_t status=(uint16_t)(N(CHG_FCP_ISR1_REG)+i);
        if(!rd(s,io,status,&stale) || (stale && !wr(s,io,status,stale)))return 0;
    }
    uint8_t cmd=(uint8_t)(count==1?(write?N(CHG_FCP_CMD_SBRWR):N(CHG_FCP_CMD_SBRRD)):
                                            (write?N(CHG_FCP_CMD_MBRWR):N(CHG_FCP_CMD_MBRRD)));
    if(!wr(s,io,N(CHG_FCP_CMD_REG),cmd) || !wr(s,io,N(CHG_FCP_ADDR_REG),(uint8_t)reg))return 0;
    if(count>1 && !wr(s,io,N(CHG_FCP_LEN_REG),(uint8_t)count))return 0;
    if(write)for(unsigned i=0;i<count;i++)if(!wr(s,io,(uint16_t)(N(CHG_FCP_WDATA_REG)+i),data[i]))return 0;
    /* Conservative ambiguity accounting includes the trigger read/modify/write:
     * failed transport can conceal that the adapter accepted a write. */
    if(write)s->write_may_have_reached=1;
    if(!field(s,io,N(CHG_FCP_CTRL_REG),N(CHG_FCP_SNDCMD_MSK),N(CHG_FCP_SNDCMD_MSK)) || !complete(s,io))return 0;
    if(!write)for(unsigned i=0;i<count;i++)if(!rd(s,io,(uint16_t)(N(CHG_FCP_RDATA_REG)+i),data+i))return 0;
    s->commands++;s->write_may_have_reached=0;return 1;
}
static enum bky_accp_result transfer(struct bky_accp*s,const struct bky_accp_io*io,
    unsigned reg,uint8_t*data,size_t count,int write)
{
    uint8_t shadow[256];
    if(!arguments(s,io) || !data || !count || reg>255 || count>256-reg)return BKY_ACCP_ARGUMENT;
    if(!s->owned || !s->ready)return s->result=BKY_ACCP_NOT_READY;
    if(io->acquire(io->context)<=0)return s->result=BKY_ACCP_OWNER;
    s->result=BKY_ACCP_OK;s->write_may_have_reached=0;
    /* Each bounded chunk has native <=5 read attempts. No recursion or adapter
     * address wrap, and no partial read is published as a successful result. */
    for(size_t done=0;done<count;) {
        unsigned n=(unsigned)(count-done);if(n>N(FCP_DATA_LEN))n=N(FCP_DATA_LEN);
        /* Native SCP writes each adapter byte through SBRWR. Do not assume
         * MBRWR support merely because a command macro is present. */
        if(write)n=1;
        s->deadline_us=io->now_us(io->context)+2000000;
        if(write)for(unsigned i=0;i<n;i++)shadow[done+i]=data[done+i];
        unsigned attempt;
        for(attempt=0;attempt<(write?1:N(FCP_RETRY_TIME));attempt++) {
            if(command(s,io,reg+(unsigned)done,shadow+done,n,write))break;
            if(write || s->result==BKY_ACCP_IO || s->result==BKY_ACCP_CANCELLED ||
               s->result==BKY_ACCP_VERIFY || !restart(s,io))break;
            s->result=BKY_ACCP_OK;
        }
        if(s->result!=BKY_ACCP_OK || attempt==(write?1:N(FCP_RETRY_TIME))) {
            if(s->result==BKY_ACCP_OK)s->result=BKY_ACCP_TIMEOUT;
            if(write && s->write_may_have_reached)s->result=BKY_ACCP_WRITE_UNCERTAIN;
            s->ready=0;break;
        }
        done+=n;
    }
    if(s->result==BKY_ACCP_OK && !write)for(size_t i=0;i<count;i++)data[i]=shadow[i];
    io->release(io->context);return s->result;
}
enum bky_accp_result bky_accp_read(struct bky_accp*s,const struct bky_accp_io*io,
    unsigned reg,uint8_t*data,size_t count)
{return transfer(s,io,reg,data,count,0);}
enum bky_accp_result bky_accp_probe_type(struct bky_accp *s,const struct bky_accp_io *io,uint8_t *out)
{
    if(!arguments(s,io) || !out)return BKY_ACCP_ARGUMENT;
    if(!s->owned || !s->ready)return s->result=BKY_ACCP_NOT_READY;
    if(io->acquire(io->context)<=0)return s->result=BKY_ACCP_OWNER;
    s->deadline_us=io->now_us(io->context)+2000000;s->result=BKY_ACCP_OK;
    uint8_t v,ctrl,status,flag;
    if(command(s,io,0x7e,&v,1,0))*out=v;
    else if(s->result==BKY_ACCP_NACK && !(s->isr[0]&N(CHG_FCP_ACK)) &&
            !s->isr[1] && !s->isr[2] && !s->isr[3]) {
        int clean=rd(s,io,N(CHG_FCP_CTRL_REG),&ctrl) && !(ctrl&N(CHG_FCP_SNDCMD_MSK)) &&
            rd(s,io,N(CHG_FCP_STATUS_REG),&status) && good(status) &&
            wr(s,io,N(CHG_FCP_ISR1_REG),s->isr[0]) && rd(s,io,N(CHG_FCP_ISR1_REG),&flag) && !(flag&N(CHG_FCP_NACK));
        if(clean)s->result=BKY_ACCP_NACK;
        else {s->ready=0;if(s->result==BKY_ACCP_NACK)s->result=BKY_ACCP_VERIFY;}
    } else s->ready=0;
    io->release(io->context);return s->result;
}
enum bky_accp_result bky_accp_write(struct bky_accp*s,const struct bky_accp_io*io,
    unsigned reg,const uint8_t*data,size_t count)
{
    /* Private copy keeps the public write buffer const and <=256 bytes. */
    uint8_t copy[256];
    if(!data || !count || count>sizeof(copy))return BKY_ACCP_ARGUMENT;
    for(size_t i=0;i<count;i++)copy[i]=data[i];
    return transfer(s,io,reg,copy,count,1);
}
enum bky_accp_result bky_accp_release(struct bky_accp*s,const struct bky_accp_io*io)
{
    uint8_t ctrl,det,after;int ok=1;
    if(!arguments(s,io))return BKY_ACCP_ARGUMENT;
    if(!s->owned)return s->result=BKY_ACCP_OWNER;
    if(io->acquire(io->context)<=0)return s->result=BKY_ACCP_OWNER;
    /* Teardown of our engine must still be attempted after supervisor veto.
     * It cannot prove the adapter is back at5V: caller must measure/rollback. */
    s->off_verified=0;s->ready=0;
    uint8_t cm=N(CHG_FCP_EN_MSK)|N(CHG_FCP_SNDCMD_MSK)|N(CHG_FCP_MSTR_RST_MSK);
    uint8_t dm=N(CHG_FCP_DET_EN_MSK)|N(CHG_FCP_CMP_EN_MSK);
    if(io->read(io->context,N(CHG_FCP_CTRL_REG),&ctrl)<=0 ||
       io->read(io->context,N(CHG_FCP_DET_CTRL_REG),&det)<=0)ok=0;
    else {
        if(io->write(io->context,N(CHG_FCP_CTRL_REG),(uint8_t)(ctrl&~cm))<=0)ok=0;
        if(io->write(io->context,N(CHG_FCP_DET_CTRL_REG),(uint8_t)(det&~dm))<=0)ok=0;
        if(io->read(io->context,N(CHG_FCP_CTRL_REG),&after)<=0 || (after&cm))ok=0;
        if(io->read(io->context,N(CHG_FCP_DET_CTRL_REG),&after)<=0 || (after&dm))ok=0;
    }
    if(ok) {s->off_verified=1;s->owned=0;s->result=BKY_ACCP_OK;}
    else s->result=BKY_ACCP_IO;
    io->release(io->context);return s->result;
}
