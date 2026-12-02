/* SPDX-License-Identifier: GPL-2.0-only */
#include "hifi-dispatch.h"

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0]|((uint16_t)p[1]<<8));
}
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|
        ((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}

enum bky_hifi_dispatch_status bky_hifi_dispatch_init(
    struct bky_hifi_dispatch *d,struct bky_hifi_mailbox_ring *rx,
    bky_hifi_dispatch_other other,void *context)
{
    if(!d || !rx || rx->direction!=BKY_HIFI_MAILBOX_RX ||
       !rx->region || !rx->barrier)return BKY_HIFI_DISPATCH_ARGUMENT;
    *d=(struct bky_hifi_dispatch){0};
    d->rx=rx;d->other=other;d->other_context=context;
    return BKY_HIFI_DISPATCH_OK;
}

enum bky_hifi_dispatch_status bky_hifi_dispatch_bind(
    struct bky_hifi_dispatch *d,uint16_t device,uint16_t mode,
    struct bky_hifi_stream *stream,const struct bky_hifi_stream_ops *ops)
{
    if(!d)return BKY_HIFI_DISPATCH_ARGUMENT;
    if(d->active)return BKY_HIFI_DISPATCH_REENTRANT;
    if(!d->rx || !stream || !ops || !ops->send || !ops->period ||
       device!=0 || mode>1 || d->binding_count>=BKY_HIFI_DISPATCH_STREAMS)
        return BKY_HIFI_DISPATCH_ARGUMENT;
    for(size_t i=0;i<d->binding_count;i++) {
        const struct bky_hifi_dispatch_binding *b=&d->bindings[i];
        if(b->stream==stream || (b->device==device && b->mode==mode))
            return BKY_HIFI_DISPATCH_ARGUMENT;
    }
    d->bindings[d->binding_count++]=(struct bky_hifi_dispatch_binding){
        device,mode,stream,*ops};
    return BKY_HIFI_DISPATCH_OK;
}

static enum bky_hifi_dispatch_status deliver(struct bky_hifi_dispatch *d,
    const uint8_t *record,size_t bytes,struct bky_hifi_dispatch_result *r)
{
    uint32_t code,length;
    uint16_t type,device,mode;
    const uint8_t *payload;
    if(bytes<36 || bytes>BKY_HIFI_DISPATCH_RECORD_BYTES ||
       get32(record)!=UINT32_C(0xa5a5a5a5))return BKY_HIFI_DISPATCH_BAD_RECORD;
    code=get32(record+20);length=get32(record+32);
    if(length>bytes-36 || ((36u+length+3u)&~3u)!=bytes)
        return BKY_HIFI_DISPATCH_BAD_RECORD;
    if(code!=BKY_HIFI_MAILBOX_RX_AUDIO) {
        r->other++;
        if(d->other) {
            if(d->other(d->other_context,record,bytes,code)!=0)
                return BKY_HIFI_DISPATCH_OTHER_ERROR;
        } else r->ignored++;
        return BKY_HIFI_DISPATCH_OK;
    }
    if(length<8)return BKY_HIFI_DISPATCH_BAD_RECORD;
    payload=record+36;type=get16(payload);device=get16(payload+2);
    mode=get16(payload+4);
    if(type!=UINT16_C(0xdd2d) && type!=UINT16_C(0xdda0)) {
        r->ignored++;return BKY_HIFI_DISPATCH_OK;
    }
    for(size_t i=0;i<d->binding_count;i++) {
        const struct bky_hifi_dispatch_binding *b=&d->bindings[i];
        struct bky_hifi_stream *s=b->stream;
        if(b->device!=device || b->mode!=mode)continue;
        /* CLOSED/EMPTY/reset streams no longer own a DSP transaction. Do not
         * turn delayed messages into activity or fault an unrelated stream. */
        if((type==UINT16_C(0xdd2d) && s->state!=BKY_HIFI_STREAM_RUNNING) ||
           (type==UINT16_C(0xdda0) && s->state!=BKY_HIFI_STREAM_STOPPING)) {
            r->ignored++;return BKY_HIFI_DISPATCH_OK;
        }
        if(s->config.device!=device || s->config.mode!=mode)
            return BKY_HIFI_DISPATCH_ARGUMENT;
        r->pcm++;
        r->stream_status=type==UINT16_C(0xdd2d) ?
            bky_hifi_stream_period(s,&b->ops,payload,length) :
            bky_hifi_stream_stop_complete(s,payload,length);
        return r->stream_status==BKY_HIFI_STREAM_OK ?
            BKY_HIFI_DISPATCH_OK : BKY_HIFI_DISPATCH_STREAM_ERROR;
    }
    r->ignored++;
    return BKY_HIFI_DISPATCH_OK;
}

enum bky_hifi_dispatch_status bky_hifi_dispatch_drain(
    struct bky_hifi_dispatch *d,uint8_t *scratch,size_t capacity,
    size_t budget,uint32_t timestamp,struct bky_hifi_dispatch_result *result)
{
    struct bky_hifi_dispatch_result r={0};
    enum bky_hifi_dispatch_status status=BKY_HIFI_DISPATCH_OK;
    if(!d || !result)return BKY_HIFI_DISPATCH_ARGUMENT;
    /* Do not touch an outer invocation's scratch or result on recursion. */
    if(d->active)return BKY_HIFI_DISPATCH_REENTRANT;
    if(!scratch || capacity<BKY_HIFI_DISPATCH_RECORD_BYTES || !budget ||
       !d->rx || d->rx->direction!=BKY_HIFI_MAILBOX_RX ||
       d->binding_count>BKY_HIFI_DISPATCH_STREAMS)
        return BKY_HIFI_DISPATCH_ARGUMENT;
    d->active=1;
    while(r.consumed<budget) {
        size_t bytes=0;
        r.ring_status=bky_hifi_mailbox_ring_read(d->rx,scratch,capacity,
            &bytes,timestamp);
        if(r.ring_status==BKY_HIFI_MAILBOX_EMPTY)break;
        if(r.ring_status!=BKY_HIFI_MAILBOX_OK) {
            status=BKY_HIFI_DISPATCH_RING_ERROR;break;
        }
        /* ring_read has committed rear. Never retry this record if the
         * callback faults: that would duplicate an ACX packet completion. */
        r.consumed++;
        status=deliver(d,scratch,bytes,&r);
        if(status!=BKY_HIFI_DISPATCH_OK)break;
    }
    r.reschedule=(status==BKY_HIFI_DISPATCH_OK && r.consumed==budget);
    d->active=0;
    *result=r;
    return status;
}
