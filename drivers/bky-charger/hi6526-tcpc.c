/* SPDX-License-Identifier: GPL-2.0-only */
#include "hi6526-tcpc.h"
#include "tcpc-native.h"
#define T(n) BKY_TCPC_TCPC_V10_REG_##n
#define RX_ALERT (T(ALERT_RX_STATUS)|T(RX_OVERFLOW))
#define TX_ALERT (T(ALERT_TX_SUCCESS)|T(ALERT_TX_FAILED)|T(ALERT_TX_DISCARDED))
static enum bky_tcpc_result done(struct bky_tcpc *s,enum bky_tcpc_result r)
{s->result=r;return r;}
static int valid(const struct bky_tcpc_io *io)
{return io && io->read && io->write && io->now_us && io->service;}
static int readn(struct bky_tcpc *s,const struct bky_tcpc_io *io,unsigned r,uint8_t *v,size_t n)
{s->reads++;return io->read(io->context,(uint16_t)r,v,n)>0;}
static int writen(struct bky_tcpc *s,const struct bky_tcpc_io *io,unsigned r,const uint8_t *v,size_t n)
{s->writes++;return io->write(io->context,(uint16_t)r,v,n)>0;}
static int write8(struct bky_tcpc *s,const struct bky_tcpc_io *io,unsigned r,uint8_t v)
{return writen(s,io,r,&v,1);}
static unsigned le16(const uint8_t *v){return v[0]|((unsigned)v[1]<<8);}
static int clear(struct bky_tcpc *s,const struct bky_tcpc_io *io,unsigned flags)
{
    /* Only this protocol owner's latched PD events, never FAULT/CC/POWER. */
    unsigned owned=RX_ALERT|TX_ALERT|T(ALERT_RX_HARD_RST);
    if(flags&~owned)return 0;
    uint8_t bytes[2]={(uint8_t)flags,(uint8_t)(flags>>8)};
    return writen(s,io,T(ALERT),bytes,2);
}
static enum bky_tcpc_result port(struct bky_tcpc *s,const struct bky_tcpc_io *io)
{
    uint8_t bytes[3];
    if(io->service(io->context)<=0)return BKY_TCPC_CANCELLED;
    if(!readn(s,io,T(CC_STATUS),bytes,3))return BKY_TCPC_IO;
    s->cc=bytes[0];s->power=bytes[1];s->fault=bytes[2];
    if(s->fault || (s->power&(T(POWER_STATUS_SRC_VBUS)|T(POWER_STATUS_SRC_HV))))return BKY_TCPC_FAULT;
    unsigned cc1=s->cc&3,cc2=(s->cc>>2)&3;
    if((s->power&5)!=5 || (s->cc&0x20) || !(s->cc&0x10) ||
        !((cc1 && !cc2) || (cc2 && !cc1)))return BKY_TCPC_DETACHED;
    return BKY_TCPC_OK;
}
static int verified8(struct bky_tcpc *s,const struct bky_tcpc_io *io,unsigned reg,uint8_t value)
{uint8_t readback;return write8(s,io,reg,value) && readn(s,io,reg,&readback,1) && value==readback;}
enum bky_tcpc_result bky_tcpc_start(struct bky_tcpc *s,const struct bky_tcpc_io *io)
{
    if(!s || !valid(io))return BKY_TCPC_ARGUMENT;
    if(s->owned)return done(s,BKY_TCPC_NOT_READY);
    *s=(struct bky_tcpc){0};enum bky_tcpc_result r=port(s,io);
    if(r!=BKY_TCPC_OK)return done(s,r);
    uint8_t status[4],saved[2],tx;
    if(!readn(s,io,T(ALERT),status,4) || !readn(s,io,T(MSG_HDR_INFO),saved,2) ||
        !readn(s,io,T(TRANSMIT),&tx,1))return done(s,BKY_TCPC_IO);
    s->alert=(uint16_t)le16(status);s->alert_mask=(uint16_t)le16(status+2);
    /* Do not take over an in-flight packet or an already active PD owner. */
    if(saved[1] || (tx&7) || (s->alert&(RX_ALERT|TX_ALERT|T(ALERT_RX_HARD_RST))))return done(s,BKY_TCPC_NOT_READY);
    s->saved_header=saved[0];s->saved_rx=saved[1];s->saved_valid=1;s->owned=1;
    uint8_t header=(uint8_t)T(MSG_HDR_INFO_SET)(0,0,1); /* sink/UFP, PD2.0 */
    uint8_t receive=BKY_TCPC_TCPC_RX_CAP_SOP|BKY_TCPC_TCPC_RX_CAP_HARD_RESET;
    if(!verified8(s,io,T(MSG_HDR_INFO),header) || !verified8(s,io,T(RX_DETECT),receive))return done(s,BKY_TCPC_VERIFY);
    s->ready=1;return done(s,BKY_TCPC_OK);
}
enum bky_tcpc_result bky_tcpc_poll(struct bky_tcpc *s,const struct bky_tcpc_io *io)
{
    if(!s || !valid(io))return BKY_TCPC_ARGUMENT;
    if(!s->ready || !s->owned)return done(s,BKY_TCPC_NOT_READY);
    enum bky_tcpc_result r=port(s,io);
    if(r!=BKY_TCPC_OK) {s->ready=0;return done(s,r);}
    uint8_t flags[2];if(!readn(s,io,T(ALERT),flags,2))return done(s,BKY_TCPC_IO);
    s->alert=(uint16_t)le16(flags);
    if(s->alert&T(ALERT_FAULT))return done(s,BKY_TCPC_FAULT);
    if(s->alert&T(ALERT_RX_HARD_RST)) {
        s->ready=0;s->tx_pending=0;s->rx_pending=0;
        return done(s,clear(s,io,T(ALERT_RX_HARD_RST))?BKY_TCPC_HARD_RESET:BKY_TCPC_IO);
    }
    if(s->alert&T(RX_OVERFLOW)) {s->ready=0;return done(s,BKY_TCPC_OVERFLOW);}
    s->rx_pending=!!(s->alert&T(ALERT_RX_STATUS));
    if(s->tx_pending) {
        unsigned tx=s->alert&TX_ALERT;
        if(tx) {
            s->tx_pending=0;
            if(!clear(s,io,tx))return done(s,BKY_TCPC_IO);
            if(tx&T(ALERT_TX_FAILED))return done(s,BKY_TCPC_TX_FAILED);
            if(tx&T(ALERT_TX_DISCARDED))return done(s,BKY_TCPC_TX_DISCARDED);
            s->transmitted++;s->tx_uncertain=0;
        } else {
            uint64_t now=io->now_us(io->context);
            if(now<s->tx_started_us || now-s->tx_started_us>100000) {
                s->ready=0;return done(s,BKY_TCPC_TX_TIMEOUT);
            }
        }
    }
    return done(s,BKY_TCPC_OK);
}
enum bky_tcpc_result bky_tcpc_receive(struct bky_tcpc *s,const struct bky_tcpc_io *io,struct bky_pd_message *out)
{
    if(!s || !valid(io) || !out)return BKY_TCPC_ARGUMENT;
    if(!s->ready || !s->rx_pending)return done(s,BKY_TCPC_NOT_READY);
    uint8_t bytes[32]={0};struct bky_pd_message m={0};
    /* Preserve the vendor's atomic 8-byte prefix (header + first object). */
    if(!readn(s,io,T(RX_BYTE_CNT),bytes,8))return done(s,BKY_TCPC_IO);
    m.header=(uint16_t)le16(bytes+2);m.count=(uint8_t)((m.header>>12)&7);
    if(bytes[1]!=BKY_TCPC_TCPC_TX_SOP || bytes[0]!=3+4*m.count || (m.header&0x8000))return done(s,BKY_TCPC_FRAME);
    if(m.count>1 && !readn(s,io,T(RX_DATA)+4,bytes+8,(m.count-1)*4))return done(s,BKY_TCPC_IO);
    for(unsigned i=0;i<m.count;i++) {
        const uint8_t *v=bytes+4+4*i;
        m.object[i]=(uint32_t)v[0]|((uint32_t)v[1]<<8)|((uint32_t)v[2]<<16)|((uint32_t)v[3]<<24);
    }
    if(!clear(s,io,s->alert&RX_ALERT))return done(s,BKY_TCPC_IO);
    s->rx_pending=0;s->received++;*out=m;return done(s,BKY_TCPC_OK);
}
enum bky_tcpc_result bky_tcpc_transmit(struct bky_tcpc *s,const struct bky_tcpc_io *io,const struct bky_pd_message *m)
{
    if(!s || !valid(io) || !m || m->count>7 || m->count!=((m->header>>12)&7) ||
        (m->header&0x8120))return BKY_TCPC_ARGUMENT; /* sink/UFP nonextended */
    if(!s->ready || !s->owned || s->tx_pending)return done(s,BKY_TCPC_NOT_READY);
    enum bky_tcpc_result r=port(s,io);if(r!=BKY_TCPC_OK)return done(s,r);
    uint8_t bytes[31];bytes[0]=(uint8_t)(2+4*m->count);bytes[1]=(uint8_t)m->header;bytes[2]=(uint8_t)(m->header>>8);
    for(unsigned i=0;i<m->count;i++)for(unsigned j=0;j<4;j++)bytes[3+4*i+j]=(uint8_t)(m->object[i]>>(8*j));
    if(!writen(s,io,T(TX_BYTE_CNT),bytes,3+4*m->count))return done(s,BKY_TCPC_IO);
    s->tx_pending=1;s->tx_uncertain=1;s->tx_started_us=io->now_us(io->context);
    if(!write8(s,io,T(TRANSMIT),(uint8_t)T(TRANSMIT_SET)(BKY_TCPC_TCPC_TX_SOP)))return done(s,BKY_TCPC_IO);
    return done(s,BKY_TCPC_OK);
}
enum bky_tcpc_result bky_tcpc_release(struct bky_tcpc *s,const struct bky_tcpc_io *io)
{
    if(!s || !valid(io))return BKY_TCPC_ARGUMENT;
    if(!s->owned)return done(s,BKY_TCPC_OK);
    s->ready=0;
    /* Ambiguous/in-flight TX needs platform policy recovery, not a replay. */
    if(s->tx_pending)return done(s,BKY_TCPC_NOT_READY);
    if(!s->saved_valid || !verified8(s,io,T(RX_DETECT),0) ||
        !verified8(s,io,T(MSG_HDR_INFO),s->saved_header) ||
        !verified8(s,io,T(RX_DETECT),s->saved_rx))return done(s,BKY_TCPC_VERIFY);
    s->owned=0;s->restored=1;return done(s,BKY_TCPC_OK);
}
