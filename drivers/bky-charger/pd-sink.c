/* SPDX-License-Identifier: GPL-2.0-only */
/* Huawei pd_policy_engine_snk.c/pd_process_evt_snk.c fixed-sink path. */
#include "pd-sink.h"
#include "tcpc-native.h"
#define C(n) BKY_TCPC_PD_CTRL_##n
#define D(n) BKY_TCPC_PD_DATA_##n
#define TIMER(n) BKY_TCPC_PD_TIMER_##n##_US
static int io_valid(const struct bky_pd_sink_io *io)
{return io && io->send && io->stop_charge;}
static int failed(struct bky_pd_sink *s,const struct bky_pd_sink_io *io,enum bky_pd_sink_reason reason)
{
    s->contract_valid=0;s->state=BKY_PD_FAILED;s->reason=reason;
    if(io->stop_charge(io->context)<=0)s->reason=BKY_PD_STOP_FAILED;
    return 0;
}
static int send(struct bky_pd_sink *s,const struct bky_pd_sink_io *io,unsigned type,const uint32_t *v,unsigned n)
{
    struct bky_pd_message m={.header=bky_pd_sink_header(type,s->revision,s->tx_id,n),.count=(uint8_t)n};
    for(unsigned i=0;i<n;i++)m.object[i]=v[i];
    if(io->send(io->context,&m)<=0)return failed(s,io,BKY_PD_TRANSPORT);
    s->tx_id=(uint8_t)((s->tx_id+1)&7);s->sent++;return 1;
}
int bky_pd_sink_start(struct bky_pd_sink *s,const struct bky_pd_sink_io *io,
    uint64_t now,unsigned mv,unsigned ma,unsigned mw)
{
    if(!s || !io_valid(io) || mv<5000 || !ma || !mw)return 0;
    *s=(struct bky_pd_sink){.state=BKY_PD_WAIT_CAPS,.revision=1,.entered_us=now,
        .last_us=now,.max_mv=mv,.max_ma=ma,.max_mw=mw};
    if(io->stop_charge(io->context)<=0)return failed(s,io,BKY_PD_STOP_FAILED);
    return 1;
}
int bky_pd_sink_stop(struct bky_pd_sink *s,const struct bky_pd_sink_io *io)
{
    if(!s || !io_valid(io))return 0;
    s->contract_valid=0;s->state=BKY_PD_OFF;
    if(io->stop_charge(io->context)<=0) {s->reason=BKY_PD_STOP_FAILED;return 0;}
    return 1;
}
static int select_request(struct bky_pd_sink *s,const struct bky_pd_sink_io *io,
    const struct bky_pd_message *m,uint64_t now)
{
    s->contract_valid=0;
    if(io->stop_charge(io->context)<=0)return failed(s,io,BKY_PD_STOP_FAILED);
    if(!bky_pd_fixed_request(m->object,m->count,s->max_mv,s->max_ma,s->max_mw,&s->request))return failed(s,io,BKY_PD_NO_MATCH);
    s->state=BKY_PD_WAIT_ACCEPT;s->entered_us=now;s->reason=BKY_PD_PROGRESS;
    return send(s,io,D(REQUEST),&s->request.rdo,1);
}
int bky_pd_sink_step(struct bky_pd_sink *s,const struct bky_pd_sink_io *io,
    const struct bky_pd_sink_sample *v,const struct bky_pd_message *m)
{
    if(!s || !io_valid(io) || !v)return 0;
    if(s->state==BKY_PD_OFF || s->state==BKY_PD_FAILED)return 0;
    if(v->now_us<s->last_us || !v->attached || !v->safe)return failed(s,io,BKY_PD_LINK);
    s->last_us=v->now_us;
    if(m) {
        unsigned type=m->header&31,count=(m->header>>12)&7,revision=(m->header>>6)&3,id=(m->header>>9)&7;
        if(count!=m->count || (m->header&0x8000) || !(m->header&0x100) || !revision || revision>2)
            return failed(s,io,BKY_PD_PROTOCOL);
        if(!count && type==C(SOFT_RESET)) {
            s->contract_valid=0;s->tx_id=0;s->rx_valid=0;s->state=BKY_PD_WAIT_CAPS;s->entered_us=v->now_us;
            if(io->stop_charge(io->context)<=0)return failed(s,io,BKY_PD_STOP_FAILED);
            return send(s,io,C(ACCEPT),NULL,0);
        }
        if(s->rx_valid && s->rx_id==id) {s->duplicates++;goto deadlines;}
        s->rx_valid=1;s->rx_id=(uint8_t)id;s->received++;
        if(revision<s->revision)s->revision=(uint8_t)revision;
        if(count && type==D(SOURCE_CAP))return select_request(s,io,m,v->now_us);
        if(!count) {
            if(type==C(ACCEPT) && s->state==BKY_PD_WAIT_ACCEPT) {
                s->state=BKY_PD_WAIT_POWER;s->entered_us=v->now_us;
            } else if(type==C(PS_RDY) && s->state==BKY_PD_WAIT_POWER) {
                s->state=BKY_PD_MEASURE_POWER; /* wait for a post-PS_RDY ADC */
                s->entered_us=v->now_us;
            } else if((type==C(REJECT) || type==C(WAIT)) && s->state==BKY_PD_WAIT_ACCEPT)
                return failed(s,io,BKY_PD_REJECTED);
            else if(type==C(GET_SINK_CAP)) {
                const uint32_t sink[]={0x190c8,0x2d0c8};
                if(!send(s,io,D(SINK_CAP),sink,2))return 0;
            } else if(type==C(DR_SWAP) || type==C(PR_SWAP) || type==C(VCONN_SWAP)) {
                if(!send(s,io,C(REJECT),NULL,0))return 0;
            }
        }
    }
deadlines:;
    uint64_t elapsed=v->now_us-s->entered_us;
    if((s->state==BKY_PD_WAIT_CAPS && elapsed>=TIMER(SINK_WAIT_CAP)) ||
       (s->state==BKY_PD_WAIT_ACCEPT && elapsed>=TIMER(SENDER_RESPONSE)) ||
       ((s->state==BKY_PD_WAIT_POWER || s->state==BKY_PD_MEASURE_POWER) && elapsed>=TIMER(PS_TRANSITION)))
        return failed(s,io,BKY_PD_RESPONSE_TIMEOUT);
    if(s->state==BKY_PD_MEASURE_POWER || s->state==BKY_PD_READY) {
        if(!v->measured_us || v->measured_us>v->now_us || v->now_us-v->measured_us>100000)
            return s->state==BKY_PD_READY?failed(s,io,BKY_PD_MEASUREMENT):1;
        if(s->state==BKY_PD_MEASURE_POWER && v->measured_us<=s->entered_us)return 1;
        unsigned tolerance=s->request.mv/10;
        if(v->vbus_mv<s->request.mv-tolerance || v->vbus_mv>s->request.mv+tolerance)
            return failed(s,io,BKY_PD_MEASUREMENT);
        s->contract_valid=1;s->state=BKY_PD_READY;s->reason=BKY_PD_CONTRACT;
    }
    return 1;
}
