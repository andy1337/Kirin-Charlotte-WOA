/* SPDX-License-Identifier: GPL-2.0-only */
/* Huawei adapter_protocol_ufcs.c/base.c fixed exchanges and async responses.
 * Authentication provider is an explicit dependency; no permissive timeout. */
#include "ufcs-adapter.h"
#include "ufcs-native.h"
#include "ufcs-chip-native.h"
#define U(n) BKY_HWUFCS_##n
#define RESPONSE_US (BKY_UFCS_CHIP_WAIT_ACK_RETRY*1000U)
static int valid(const struct bky_ufcs_adapter_io *io)
{return io && io->send && io->receive && io->now_us && io->delay_us && io->service && io->stop_charge;}
static enum bky_ufcs_adapter_result fail(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,enum bky_ufcs_adapter_result r)
{
    s->contract_valid=0;s->request_completed_us=0;s->ready=0;s->result=r;
    if(io->stop_charge(io->context)<=0)s->result=BKY_UA_STOP_FAILED;
    return s->result;
}
static int alive(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io)
{
    if(io->service(io->context)>0)return 1;
    fail(s,io,BKY_UA_CANCELLED);return 0;
}
static int send_to(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,unsigned address,unsigned type,unsigned command,const uint8_t *v,size_t length)
{
    if(!alive(s,io))return 0;
    struct bky_ufcs_packet p={.type=(uint8_t)type,.command=(uint16_t)command,.version=U(MSG_PROT_VERSION),
        .address=(uint8_t)address,.number=s->tx_number,.length=(uint16_t)length};
    if(length>sizeof(p.data)) {fail(s,io,BKY_UA_ARGUMENT);return 0;}
    for(size_t i=0;i<length;i++)p.data[i]=v[i];
    if(io->send(io->context,&p)<=0) {fail(s,io,BKY_UA_IO);return 0;}
    s->sent++;s->tx_number=(uint8_t)((s->tx_number+1)%U(MSG_MAX_COUNTER));return 1;
}
static int send(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,unsigned type,unsigned command,const uint8_t *v,size_t length)
{return send_to(s,io,U(DEV_ADDRESS_SOURCE),type,command,v,length);}
static int control(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,unsigned command)
{return send(s,io,U(MSG_TYPE_CONTROL),command,NULL,0);}
static int information(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,unsigned command)
{
    uint8_t bytes[8];int r;
    if(command==U(CTL_MSG_GET_DEVICE_INFO))r=io->device_info?io->device_info(io->context,bytes):0;
    else r=io->sink_info?io->sink_info(io->context,bytes):0;
    if(r<=0)return 0;
    return send(s,io,U(MSG_TYPE_DATA),command==U(CTL_MSG_GET_DEVICE_INFO)?U(DATA_MSG_DEVICE_INFO):U(DATA_MSG_SINK_INFO),bytes,8);
}
static int refuse(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,const struct bky_ufcs_packet *p)
{
    uint8_t bytes[4]={p->number,p->type,(uint8_t)p->command,U(REFUSE_REASON_NOT_SUPPORT)};
    return send(s,io,U(MSG_TYPE_DATA),U(DATA_MSG_REFUSE),bytes,4);
}
static int power_change(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,const struct bky_ufcs_packet *p)
{
    if(!p->length || p->length%U(POWER_CHANGE_DATA_SIZE) || p->length>U(POWER_CHANGE_MAX_OUTPUT_MODE)*3)return 0;
    for(unsigned i=0;i<p->length;i+=3) {
        unsigned raw=((unsigned)p->data[i]<<16)|((unsigned)p->data[i+1]<<8)|p->data[i+2];
        unsigned mode=(raw>>U(POWER_CHANGE_SHIFT_OUTPUT_MODE))&U(POWER_CHANGE_MASK_OUTPUT_MODE);
        unsigned ma=(raw&U(POWER_CHANGE_MASK_MAX_CURR))*U(POWER_CHANGE_UNIT_CURR);
        if(!mode || mode>15 || !s->max_current[mode])return 0;
        if(ma<s->max_current[mode])s->max_current[mode]=ma;
    }
    /* Any reduced budget withdraws the existing contract until reselected. */
    s->contract_valid=0;s->request_completed_us=0;
    if(io->stop_charge(io->context)<=0) {fail(s,io,BKY_UA_STOP_FAILED);return 0;}
    return 1;
}
static int wait_for(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,
    unsigned type,unsigned command,unsigned window,struct bky_ufcs_packet *out)
{
    uint64_t start=io->now_us(io->context);
    for(;;) {
        uint64_t now=io->now_us(io->context);
        if(now<start || now-start>=window) {fail(s,io,BKY_UA_TIMEOUT);return 0;}
        if(!alive(s,io))return 0;
        struct bky_ufcs_packet p={0};int r=io->receive(io->context,&p);
        if(r<0) {fail(s,io,BKY_UA_IO);return 0;}
        if(!r) {io->delay_us(io->context,1000);continue;}
        if(p.address!=U(DEV_ADDRESS_SINK) || p.version!=U(MSG_PROT_VERSION) || p.number>=U(MSG_MAX_COUNTER)) {
            fail(s,io,BKY_UA_PROTOCOL);return 0;
        }
        if(p.type==U(MSG_TYPE_CONTROL) && (p.command==U(CTL_MSG_SOFT_RESET) || p.command==U(CTL_MSG_EXIT_HWUFCS_MODE))) {
            s->tx_number=0;s->rx_valid=0;s->authenticated=0;fail(s,io,BKY_UA_RESET);return 0;
        }
        if(s->rx_valid && s->rx_number==p.number) {
            s->duplicates++;io->delay_us(io->context,1000);continue;
        }
        s->rx_valid=1;s->rx_number=p.number;s->received++;
        if(p.type==type && p.command==command) {*out=p;return 1;}
        if(p.type==U(MSG_TYPE_DATA) && p.command==U(DATA_MSG_REFUSE)) {fail(s,io,BKY_UA_REFUSED);return 0;}
        if(p.type==U(MSG_TYPE_DATA) && p.command==U(DATA_MSG_ERROR_INFO)) {
            if(p.length!=4) {fail(s,io,BKY_UA_PROTOCOL);return 0;}
            if(p.data[0] || p.data[1] || p.data[2] || p.data[3]) {fail(s,io,BKY_UA_SOURCE_FAULT);return 0;}
            io->delay_us(io->context,1000);continue;
        }
        if(p.type==U(MSG_TYPE_DATA) && p.command==U(DATA_MSG_POWER_CHANGE)) {
            if(!power_change(s,io,&p)) {if(s->ready)fail(s,io,BKY_UA_PROTOCOL);return 0;}
            /* Abort the old request; don't authorize a now-stale current. */
            fail(s,io,BKY_UA_NO_MATCH);return 0;
        }
        if(p.type==U(MSG_TYPE_CONTROL) && (p.command==U(CTL_MSG_GET_DEVICE_INFO) || p.command==U(CTL_MSG_GET_SINK_INFO))) {
            if(!information(s,io,p.command) && (!s->ready || !refuse(s,io,&p)))return 0;
        } else if(p.type==U(MSG_TYPE_CONTROL) && (p.command==U(CTL_MSG_ACK) || p.command==U(CTL_MSG_PING))) {
            /* Hardware already performs ACK responses. */
        } else if(!refuse(s,io,&p))return 0;
        io->delay_us(io->context,1000); /* bound even a stream of async requests */
    }
}
int bky_ufcs_adapter_init(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io)
{
    if(!s || !valid(io))return 0;
    *s=(struct bky_ufcs_adapter){.ready=1};
    if(io->stop_charge(io->context)<=0) {fail(s,io,BKY_UA_STOP_FAILED);return 0;}
    return 1;
}
enum bky_ufcs_adapter_result bky_ufcs_adapter_poll(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io)
{
    if(!s || !valid(io) || !s->ready)return BKY_UA_ARGUMENT;
    if(!alive(s,io))return s->result;
    struct bky_ufcs_packet p={0};int r=io->receive(io->context,&p);
    if(r<0)return fail(s,io,BKY_UA_IO);
    if(!r)return s->result=BKY_UA_OK;
    if(p.address!=U(DEV_ADDRESS_SINK) || p.version!=U(MSG_PROT_VERSION) || p.number>=U(MSG_MAX_COUNTER))return fail(s,io,BKY_UA_PROTOCOL);
    if(p.type==U(MSG_TYPE_CONTROL) && (p.command==U(CTL_MSG_SOFT_RESET) || p.command==U(CTL_MSG_EXIT_HWUFCS_MODE))) {
        s->authenticated=0;s->rx_valid=0;s->tx_number=0;return fail(s,io,BKY_UA_RESET);
    }
    if(s->rx_valid && s->rx_number==p.number) {s->duplicates++;return s->result=BKY_UA_OK;}
    s->rx_valid=1;s->rx_number=p.number;s->received++;
    if(p.type==U(MSG_TYPE_DATA) && p.command==U(DATA_MSG_POWER_CHANGE)) {
        if(!power_change(s,io,&p))return s->ready?fail(s,io,BKY_UA_PROTOCOL):s->result;
        return s->result=BKY_UA_NO_MATCH; /* reselect before re-enabling charge */
    }
    if(p.type==U(MSG_TYPE_DATA) && p.command==U(DATA_MSG_ERROR_INFO)) {
        if(p.length!=4)return fail(s,io,BKY_UA_PROTOCOL);
        if(p.data[0] || p.data[1] || p.data[2] || p.data[3])return fail(s,io,BKY_UA_SOURCE_FAULT);
        return s->result=BKY_UA_OK;
    }
    if(p.type==U(MSG_TYPE_CONTROL) && (p.command==U(CTL_MSG_GET_DEVICE_INFO) || p.command==U(CTL_MSG_GET_SINK_INFO))) {
        if(information(s,io,p.command))return s->result=BKY_UA_OK;
        if(!s->ready)return s->result;
    } else if(p.type==U(MSG_TYPE_CONTROL) && (p.command==U(CTL_MSG_ACK) || p.command==U(CTL_MSG_PING)))return s->result=BKY_UA_OK;
    if(!refuse(s,io,&p))return s->result;
    return s->result=BKY_UA_OK;
}
enum bky_ufcs_adapter_result bky_ufcs_adapter_capabilities(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io)
{
    if(!s || !valid(io) || !s->ready)return BKY_UA_ARGUMENT;
    struct bky_ufcs_packet p;size_t count;
    if(!control(s,io,U(CTL_MSG_GET_OUTPUT_CAPABILITIES)) ||
       !wait_for(s,io,U(MSG_TYPE_DATA),U(DATA_MSG_OUTPUT_CAPABILITIES),RESPONSE_US,&p))return s->result;
    if(!bky_ufcs_capabilities(p.data,p.length,s->capability,15,&count))return fail(s,io,BKY_UA_PROTOCOL);
    s->count=(uint8_t)count;
    for(unsigned i=0;i<16;i++)s->max_current[i]=0;
    for(unsigned i=0;i<count;i++)s->max_current[s->capability[i].mode]=s->capability[i].max_ma;
    return s->result=BKY_UA_OK;
}
enum bky_ufcs_adapter_result bky_ufcs_adapter_request(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,
    unsigned mode,unsigned mv,unsigned ma,int require_auth)
{
    if(!s || !valid(io) || !s->ready || !mode || mode>15)return BKY_UA_ARGUMENT;
    if(require_auth && !s->authenticated)return s->result=BKY_UA_AUTH_UNAVAILABLE;
    const struct bky_ufcs_capability *cap=NULL;
    for(unsigned i=0;i<s->count;i++)if(s->capability[i].mode==mode)cap=s->capability+i;
    uint8_t data[8];struct bky_ufcs_packet p;
    if(!cap || ma>s->max_current[mode] || !bky_ufcs_request(cap,mv,ma,data))return s->result=BKY_UA_NO_MATCH;
    s->contract_valid=0;s->request_completed_us=0;
    if(io->stop_charge(io->context)<=0)return fail(s,io,BKY_UA_STOP_FAILED);
    if(!send(s,io,U(MSG_TYPE_DATA),U(DATA_MSG_REQUEST),data,8) ||
       !wait_for(s,io,U(MSG_TYPE_CONTROL),U(CTL_MSG_ACCEPT),RESPONSE_US,&p) ||
       !wait_for(s,io,U(MSG_TYPE_CONTROL),U(CTL_MSG_POWER_READY),RESPONSE_US*U(POWER_READY_RETRY),&p))return s->result;
    s->requested_mv=mv;s->requested_ma=ma;s->request_completed_us=io->now_us(io->context);
    return s->result=BKY_UA_OK;
}
enum bky_ufcs_adapter_result bky_ufcs_adapter_confirm(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,
    uint64_t measured_us,unsigned measured_mv)
{
    if(!s || !valid(io) || !s->ready || !s->request_completed_us)return BKY_UA_ARGUMENT;
    uint64_t now=io->now_us(io->context);unsigned tolerance=s->requested_mv/10;
    if(!alive(s,io))return s->result;
    if(measured_us<=s->request_completed_us || measured_us>now || now-measured_us>100000 ||
        measured_mv<s->requested_mv-tolerance || measured_mv>s->requested_mv+tolerance)return fail(s,io,BKY_UA_MEASUREMENT);
    s->contract_valid=1;return s->result=BKY_UA_OK;
}
enum bky_ufcs_adapter_result bky_ufcs_adapter_query(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,
    unsigned command,uint8_t *bytes,size_t length)
{
    unsigned response;
    if(!s || !valid(io) || !s->ready || !bytes)return BKY_UA_ARGUMENT;
    switch(command) {
    case U(CTL_MSG_GET_SOURCE_INFO):response=U(DATA_MSG_SOURCE_INFO);if(length!=8)return BKY_UA_ARGUMENT;break;
    case U(CTL_MSG_GET_DEVICE_INFO):response=U(DATA_MSG_DEVICE_INFO);if(length!=8)return BKY_UA_ARGUMENT;break;
    case U(CTL_MSG_GET_ERROR_INFO):response=U(DATA_MSG_ERROR_INFO);if(length!=4)return BKY_UA_ARGUMENT;break;
    default:return BKY_UA_ARGUMENT;
    }
    struct bky_ufcs_packet p;
    if(!control(s,io,command) || !wait_for(s,io,U(MSG_TYPE_DATA),response,RESPONSE_US,&p))return s->result;
    if(p.length!=length)return fail(s,io,BKY_UA_PROTOCOL);
    for(size_t i=0;i<length;i++)bytes[i]=p.data[i];
    return s->result=BKY_UA_OK;
}
enum bky_ufcs_adapter_result bky_ufcs_adapter_cable(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,uint8_t bytes[8])
{
    if(!s || !valid(io) || !s->ready || !bytes || !io->cable_reset)return BKY_UA_ARGUMENT;
    struct bky_ufcs_packet p={0};int ok=0,started=0;
    if(!control(s,io,U(CTL_MSG_START_CABLE_DETECT)))return s->result;
    started=1;
    if(!wait_for(s,io,U(MSG_TYPE_CONTROL),U(CTL_MSG_ACCEPT),RESPONSE_US,&p))goto out;
    if(!send_to(s,io,U(DEV_ADDRESS_CABLE_ELECTRONIC_LABEL),U(MSG_TYPE_CONTROL),U(CTL_MSG_GET_CABLE_INFO),NULL,0) ||
       !wait_for(s,io,U(MSG_TYPE_DATA),U(DATA_MSG_CABLE_INFO),RESPONSE_US,&p))goto out;
    if(p.length!=8) {fail(s,io,BKY_UA_PROTOCOL);goto out;}
    ok=1;
out:;
    enum bky_ufcs_adapter_result prior=s->result;
    if(started) {
        if(io->cable_reset(io->context)<=0 || !control(s,io,U(CTL_MSG_END_CABLE_DETECT)))return fail(s,io,BKY_UA_IO);
    }
    if(ok) {for(unsigned i=0;i<8;i++)bytes[i]=p.data[i];s->result=BKY_UA_OK;}
    else s->result=prior;
    return s->result;
}
enum bky_ufcs_adapter_result bky_ufcs_adapter_watchdog(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,unsigned ms)
{
    if(!s || !valid(io) || !s->ready || ms>65535)return BKY_UA_ARGUMENT;
    uint8_t bytes[2]={(uint8_t)(ms>>8),(uint8_t)ms};struct bky_ufcs_packet p;
    if(!send(s,io,U(MSG_TYPE_DATA),U(DATA_MSG_CONFIG_WATCHDOG),bytes,2) ||
       !wait_for(s,io,U(MSG_TYPE_CONTROL),U(CTL_MSG_ACCEPT),RESPONSE_US,&p))return s->result;
    return s->result=BKY_UA_OK;
}
static void erase(void *p,size_t n){volatile uint8_t *v=p;while(n--)*v++=0;}
enum bky_ufcs_adapter_result bky_ufcs_adapter_authenticate(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io,unsigned key)
{
    if(!s || !valid(io) || !s->ready || key>255)return BKY_UA_ARGUMENT;
    s->authenticated=0;
    if(!io->random || !io->verify || !io->device_info)return s->result=BKY_UA_AUTH_UNAVAILABLE;
    uint8_t request[17]={0},transcript[33]={0};struct bky_ufcs_packet p={0};
    request[0]=(uint8_t)key;
    if(io->random(io->context,request+1,8)<=0) {s->result=BKY_UA_AUTH_UNAVAILABLE;goto out;}
    if(!send(s,io,U(MSG_TYPE_DATA),U(DATA_MSG_VERIFY_REQUEST),request,sizeof(request)) ||
       !wait_for(s,io,U(MSG_TYPE_CONTROL),U(CTL_MSG_ACCEPT),RESPONSE_US,&p) ||
       !wait_for(s,io,U(MSG_TYPE_CONTROL),U(CTL_MSG_GET_DEVICE_INFO),RESPONSE_US,&p))goto out;
    if(!information(s,io,U(CTL_MSG_GET_DEVICE_INFO))) {if(s->ready)fail(s,io,BKY_UA_IO);goto out;}
    if(!wait_for(s,io,U(MSG_TYPE_DATA),U(DATA_MSG_VERIFY_RESPONSE),RESPONSE_US,&p))goto out;
    if(p.length!=48) {fail(s,io,BKY_UA_PROTOCOL);goto out;}
    for(unsigned i=0;i<8;i++) {transcript[i]=request[i+1];transcript[i+8]=p.data[i+32];}
    for(unsigned i=0;i<16;i++)transcript[i+16]=p.data[i];transcript[32]=(uint8_t)key;
    if(io->verify(io->context,transcript,sizeof(transcript))<=0) {s->result=BKY_UA_AUTH_FAILED;goto out;}
    if(!alive(s,io))goto out;
    s->authenticated=1;s->result=BKY_UA_OK;
out:
    erase(request,sizeof(request));erase(transcript,sizeof(transcript));erase(&p,sizeof(p));return s->result;
}
enum bky_ufcs_adapter_result bky_ufcs_adapter_exit(struct bky_ufcs_adapter *s,const struct bky_ufcs_adapter_io *io)
{
    if(!s || !valid(io))return BKY_UA_ARGUMENT;
    s->contract_valid=0;s->request_completed_us=0;s->authenticated=0;
    if(io->stop_charge(io->context)<=0)return fail(s,io,BKY_UA_STOP_FAILED);
    if(s->ready && !control(s,io,U(CTL_MSG_EXIT_HWUFCS_MODE)))return s->result;
    s->ready=0;return s->result=BKY_UA_OK;
}
