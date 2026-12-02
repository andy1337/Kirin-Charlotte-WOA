/* SPDX-License-Identifier: GPL-2.0-only */
#include "itrustee-notify.h"
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static uint64_t get64(const uint8_t *p)
{
    return get32(p)|((uint64_t)get32(p+4)<<32);
}
static void decode(struct bky_tee_notify_event *e)
{
    const uint8_t *c=e->raw+8;
    if(e->type==BKY_TEE_NOTIFY_TIMER || e->type==BKY_TEE_NOTIFY_RTC) {
        e->device=get32(c);
        for(unsigned i=0;i<16;i++)e->uuid[i]=c[4+i];
        e->session=get32(c+20);e->timer_type=get32(c+24);
        e->timer_id=get32(c+28);e->timer_class=get32(c+32);e->expiry=get32(c+40);
    } else if(e->type==BKY_TEE_NOTIFY_WAKEUP || e->type==BKY_TEE_NOTIFY_SHADOW_EXIT) {
        e->thread=get32(c);
    } else if(e->type==BKY_TEE_NOTIFY_AFFINITY) {
        e->thread=get32(c);e->affinity=get64(c+8);
    } else e->target=get64(c);
}
enum bky_tee_notify_status bky_tee_notify_attach(struct bky_tee_notify *n,
    const struct bky_tee_notify_io *io,uint64_t generation)
{
    if(!n || !io || !generation || !io->current || !io->read32 ||
       !io->copy_from || !io->compare_exchange32 || !io->acquire ||
       !io->release || !io->increment32)return BKY_TEE_NOTIFY_ARGUMENT;
    if(!io->current(io->context,generation))return BKY_TEE_NOTIFY_NOT_CURRENT;
    struct bky_tee_notify_io saved=*io;
    *n=(struct bky_tee_notify){0};n->io=saved;n->generation=generation;
    return BKY_TEE_NOTIFY_OK;
}
enum bky_tee_notify_status bky_tee_notify_drain(struct bky_tee_notify *n,
    size_t budget,bky_tee_notify_deliver deliver,void *context,
    struct bky_tee_notify_result *result)
{
    struct bky_tee_notify_result r={0};
    enum bky_tee_notify_status status=BKY_TEE_NOTIFY_OK;
    if(!n || !n->io.current || !budget || !deliver || !result)
        return BKY_TEE_NOTIFY_ARGUMENT;
    if(n->active)return BKY_TEE_NOTIFY_BUSY;
    n->active=1;
    /* Budget counts delivered records; each empty scan is bounded to72.
     * Continue from slot0 as vendor get_notify_data_entry does. External
     * consumer serialization and producer filled ownership are mandatory. */
    while(r.consumed<budget) {
        unsigned found=0;
        if(!n->io.current(n->io.context,n->generation)) {
            status=BKY_TEE_NOTIFY_NOT_CURRENT;break;
        }
        for(uint32_t i=0;i<BKY_TEE_NOTIFY_ENTRIES;i++) {
            uint32_t offset=i*BKY_TEE_NOTIFY_ENTRY_BYTES;
            uint32_t header=n->io.read32(n->io.context,offset);
            if(!(header&BKY_TEE_NOTIFY_FILLED))continue;
            uint32_t type=header&~BKY_TEE_NOTIFY_FILLED;
            if(type<BKY_TEE_NOTIFY_TIMER || type>BKY_TEE_NOTIFY_AFFINITY) {
                status=BKY_TEE_NOTIFY_PROTOCOL;goto finish;
            }
            struct bky_tee_notify_event e={0};e.index=i;e.type=type;
            n->io.acquire(n->io.context);
            n->io.copy_from(n->io.context,offset,e.raw,sizeof(e.raw));
            if(get32(e.raw)!=header) {status=BKY_TEE_NOTIFY_RACE;goto finish;}
            decode(&e);
            if(!n->io.current(n->io.context,n->generation)) {
                status=BKY_TEE_NOTIFY_NOT_CURRENT;goto finish;
            }
            /* A producer must never rewrite a filled record. CAS prevents
             * overwriting a changed header, not a malicious same-value ABA. */
            n->io.release(n->io.context);
            if(n->io.compare_exchange32(n->io.context,offset,header,type)!=header) {
                status=BKY_TEE_NOTIFY_RACE;goto finish;
            }
            r.consumed++;found=1;
            uint32_t stats=BKY_TEE_NOTIFY_META+8;
            if(type==BKY_TEE_NOTIFY_WAKEUP)stats+=12;
            else if(type==BKY_TEE_NOTIFY_AFFINITY)stats+=20;
            else if(type>=BKY_TEE_NOTIFY_SHADOW)stats+=4;
            else stats=0;
            if(stats)n->io.increment32(n->io.context,stats);
            if(deliver(context,&e)!=0) {status=BKY_TEE_NOTIFY_CALLBACK_ERROR;goto finish;}
            break;
        }
        if(!found)break;
    }
finish:
    r.reschedule=status==BKY_TEE_NOTIFY_OK && r.consumed==budget;
    n->active=0;*result=r;return status;
}
enum bky_tee_notify_status bky_tee_notify_missed(struct bky_tee_notify *n,
    int (*broadcast_wake)(void *),int (*fiq_shadow)(void *,uint64_t),
    void *context,struct bky_tee_notify_missed_result *result)
{
    const uint32_t known=(UINT32_C(1)<<BKY_TEE_NOTIFY_WAKEUP)|
        (UINT32_C(1)<<BKY_TEE_NOTIFY_FIQSHADOW);
    const uint32_t offset=BKY_TEE_NOTIFY_META+8+24;
    struct bky_tee_notify_missed_result r={0};
    enum bky_tee_notify_status status=BKY_TEE_NOTIFY_OK;
    if(!n || !n->io.current || !broadcast_wake || !fiq_shadow || !result)
        return BKY_TEE_NOTIFY_ARGUMENT;
    if(n->active)return BKY_TEE_NOTIFY_BUSY;
    n->active=1;
    if(!n->io.current(n->io.context,n->generation)) {
        status=BKY_TEE_NOTIFY_NOT_CURRENT;goto finish;
    }
    n->io.acquire(n->io.context);
    r.observed=n->io.read32(n->io.context,offset);
    r.consumed=r.observed&known;r.unhandled=r.observed&~known;
    if(r.consumed) {
        n->io.release(n->io.context);
        if(n->io.compare_exchange32(n->io.context,offset,r.observed,r.unhandled)!=r.observed) {
            r.consumed=0;status=BKY_TEE_NOTIFY_RACE;goto finish;
        }
        if((r.consumed&(UINT32_C(1)<<BKY_TEE_NOTIFY_WAKEUP)) && broadcast_wake(context)!=0)
            status=BKY_TEE_NOTIFY_CALLBACK_ERROR;
        if((r.consumed&(UINT32_C(1)<<BKY_TEE_NOTIFY_FIQSHADOW)) && fiq_shadow(context,0)!=0)
            status=BKY_TEE_NOTIFY_CALLBACK_ERROR;
    }
    if(status==BKY_TEE_NOTIFY_OK && r.unhandled)status=BKY_TEE_NOTIFY_PROTOCOL;
finish:
    n->active=0;*result=r;return status;
}
