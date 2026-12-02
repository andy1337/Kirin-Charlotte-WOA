/* SPDX-License-Identifier: GPL-2.0-only */
#include "hifi-sec-auth-provider.h"

static struct bky_auth_result unavailable(void)
{
    return (struct bky_auth_result){BKY_AUTH_NOT_SUPPORTED,0};
}
static void quarantine(struct bky_sec_auth_provider *p,
    enum bky_sec_auth_provider_fault fault)
{
    if(p->outcome.fault==BKY_SEC_PROVIDER_OK)p->outcome.fault=fault;
    p->outcome.quarantined=1;
    /* Never infer secure cancellation from a callback returning an error. */
    bky_tee_memory_uncertain(p->config.memory);
}
static int owner(void *context,uint64_t generation)
{
    struct bky_sec_auth_provider *p=context;
    const struct bky_sec_auth_provider_config *c=&p->config;
    if(p->outcome.quarantined || p->validating)return 0;
    p->validating=1;
    int valid=c->owner_current(c->context,generation);
    p->validating=0;
    if(generation!=c->generation || !valid ||
       c->memory->generation!=generation || c->queue->generation!=generation ||
       c->ffa->identity.generation!=generation ||
       c->memory->state!=BKY_TEE_MEMORY_REGISTERED) {
        quarantine(p,BKY_SEC_PROVIDER_CURRENT);return 0;
    }
    return 1;
}
static int read_image(void *context,uint64_t offset,void *out,size_t bytes,size_t *actual)
{
    struct bky_sec_auth_provider *p=context;
    if(!p->active || p->callback_active || p->validating || !owner(p,p->config.generation))return -1;
    p->callback_active=1;
    int result=p->config.read(p->config.context,offset,out,bytes,actual);
    p->callback_active=0;
    return result;
}
static struct bky_auth_result initialize(void *context)
{
    struct bky_sec_auth_provider *p=context;
    if(!p->active || p->callback_active || p->validating || p->initialized ||
       !owner(p,p->config.generation))return unavailable();
    p->initialized=1;return (struct bky_auth_result){0,0};
}
static int enter(struct bky_sec_auth_provider *p)
{
    if(!p->active || p->callback_active || p->validating || !p->initialized ||
       !owner(p,p->config.generation))return 0;
    p->callback_active=1;return 1;
}
static int event_matches(struct bky_sec_auth_provider_event a,
    struct bky_sec_auth_provider_event b)
{
    return a.generation==b.generation && a.sequence==b.sequence && a.thread==b.thread;
}
static struct bky_auth_result execute(struct bky_sec_auth_provider *p,
    enum bky_tee_gp_action action,enum bky_auth_command command,
    const struct bky_auth_operation *operation)
{
    const struct bky_sec_auth_provider_config *c=&p->config;
    struct bky_tee_gp_identity identity=c->identity;
    struct bky_auth_result result=unavailable();
    struct bky_sec_auth_provider_event event={c->generation,++p->sequence,c->identity.thread};
    unsigned registered=0;
    identity.session=p->session;
    /* Reuse only a validated terminal call. Faults never reach this reset. */
    if(p->call.state!=BKY_TEE_CALL_EMPTY && p->call.state!=BKY_TEE_CALL_DONE) {
        quarantine(p,BKY_SEC_PROVIDER_CONTRACT);goto done;
    }
    bky_tee_call_init(&p->call);
    if(action==BKY_TEE_GP_OPEN)
        p->outcome.call_status=bky_tee_call_prepare_open(&p->call,c->memory,c->queue,&c->io,&identity);
    else if(action==BKY_TEE_GP_CLOSE)
        p->outcome.call_status=bky_tee_call_prepare_close(&p->call,c->memory,c->queue,&c->io,&identity);
    else
        p->outcome.call_status=bky_tee_call_prepare(&p->call,c->memory,c->queue,&c->io,&identity,command,operation);
    if(p->outcome.call_status!=BKY_TEE_CALL_OK) {
        quarantine(p,BKY_SEC_PROVIDER_PREPARE);goto done;
    }
    if(!owner(p,c->generation))goto done;
    if(!c->register_event(c->context,event)) {
        quarantine(p,BKY_SEC_PROVIDER_REGISTER);goto done;
    }
    registered=1;
    if(!owner(p,c->generation))goto done;
    p->outcome.exchange_status=bky_tee_exchange_begin(&p->exchange,&p->call,c->ffa);
    if(p->outcome.exchange_status!=BKY_TEE_EXCHANGE_OK) {
        quarantine(p,BKY_SEC_PROVIDER_EXCHANGE);goto done;
    }
    for(unsigned step=0;step<c->max_steps;step++) {
        if(!owner(p,c->generation))goto done;
        enum bky_tee_exchange_status s=bky_tee_exchange_step(&p->exchange,c->ffa_budget);
        p->outcome.exchange_status=s;p->outcome.call_status=p->exchange.call_status;
        if(s==BKY_TEE_EXCHANGE_OK) {
            result=(struct bky_auth_result){p->call.result.code,p->call.result.origin};
            goto done;
        }
        if(s==BKY_TEE_EXCHANGE_MORE)continue;
        if(s==BKY_TEE_EXCHANGE_WAIT) {
            struct bky_sec_auth_provider_event observed={0};
            enum bky_sec_auth_provider_wait wait=c->wait_event(c->context,event,&observed);
            if(wait==BKY_SEC_WAIT_TIMEOUT) {quarantine(p,BKY_SEC_PROVIDER_TIMEOUT);goto done;}
            if(wait!=BKY_SEC_WAIT_EVENT || !event_matches(event,observed)) {
                quarantine(p,BKY_SEC_PROVIDER_EVENT);goto done;
            }
            if(!owner(p,c->generation))goto done;
            s=bky_tee_exchange_wake(&p->exchange);
            p->outcome.exchange_status=s;p->outcome.call_status=p->exchange.call_status;
            if(s==BKY_TEE_EXCHANGE_OK) {
                result=(struct bky_auth_result){p->call.result.code,p->call.result.origin};
                goto done;
            }
            if(s==BKY_TEE_EXCHANGE_MORE)continue;
        }
        quarantine(p,s==BKY_TEE_EXCHANGE_AGENT ? BKY_SEC_PROVIDER_AGENT : BKY_SEC_PROVIDER_EXCHANGE);
        goto done;
    }
    quarantine(p,BKY_SEC_PROVIDER_BUDGET);
done:
    /* Preserve an assigned session even if event detach/owner validation then
     * fails. The secure open happened; losing this ID would hide a live lease. */
    if(action==BKY_TEE_GP_OPEN && p->call.action==BKY_TEE_GP_OPEN &&
       !p->call.result.code && p->call.result.session) {
        p->session=p->call.result.session;p->opened=1;
    }
    if(registered && !c->unregister_event(c->context,event))
        quarantine(p,BKY_SEC_PROVIDER_UNREGISTER);
    if(!p->outcome.quarantined)(void)owner(p,c->generation);
    /* No borrowed core descriptor or buffer survives ANY callback return.
     * Output referenced by an uncertain call is exclusively our durable bounce.
     * All input bytes have already been copied; prepare failure is covered too. */
    for(unsigned i=0;i<4;i++)if(((p->call.operation.types>>(4*i))&15u)==5)
        p->call.operation.p[i].buffer=NULL;
    if(p->outcome.quarantined)return unavailable();
    return result;
}
static int fixed_open(const struct bky_auth_uuid *uuid,uint32_t login,
    const struct bky_auth_operation *o)
{
    static const uint8_t node[8]={0x91,0x4e,0xc4,0xf7,0x70,0x90,0x5f,0x7a};
    static const uint8_t package[9]="sec_auth";
    if(!uuid || uuid->low!=UINT32_C(0x2f4a54a1) || uuid->mid!=0x2b3d ||
       uuid->high!=0x4ec7 || login!=7 || !o || o->types!=0x5500 ||
       o->started!=1 || o->cancel)return 0;
    for(unsigned i=0;i<8;i++)if(uuid->node[i]!=node[i])return 0;
    for(unsigned i=0;i<4;i++) {
        if(o->p[i].a || o->p[i].b)return 0;
        if(i<2 && (o->p[i].buffer || o->p[i].bytes))return 0;
    }
    if(!o->p[2].buffer || o->p[2].bytes!=4 || !o->p[3].buffer || o->p[3].bytes!=9)return 0;
    for(unsigned i=0;i<4;i++)if(((const uint8_t *)o->p[2].buffer)[i])return 0;
    for(unsigned i=0;i<9;i++)if(((const uint8_t *)o->p[3].buffer)[i]!=package[i])return 0;
    return 1;
}
static struct bky_auth_result open_session(void *context,const struct bky_auth_uuid *uuid,
    uint32_t login,struct bky_auth_operation *operation)
{
    struct bky_sec_auth_provider *p=context;
    if(!enter(p))return unavailable();
    struct bky_auth_result result=unavailable();
    if(p->opened || !fixed_open(uuid,login,operation))quarantine(p,BKY_SEC_PROVIDER_CONTRACT);
    else {
        result=execute(p,BKY_TEE_GP_OPEN,BKY_AUTH_INIT,NULL);
        if(!result.code) {
            p->session=p->call.result.session;
            if(!p->session) {quarantine(p,BKY_SEC_PROVIDER_CONTRACT);result=unavailable();}
            else p->opened=1;
        }
    }
    p->callback_active=0;return result;
}
static struct bky_auth_result invoke(void *context,enum bky_auth_command command,
    struct bky_auth_operation *operation)
{
    struct bky_sec_auth_provider *p=context;
    if(!enter(p))return unavailable();
    struct bky_auth_result result=unavailable();
    if(!p->opened || !bky_sec_auth_operation_valid(command,operation))
        quarantine(p,BKY_SEC_PROVIDER_CONTRACT);
    else {
        struct bky_auth_operation local=*operation;
        if(command==BKY_AUTH_VERIFY) {
            for(unsigned i=0;i<sizeof(p->bounce);i++)p->bounce[i]=0;
            local.p[1].buffer=p->bounce;
        }
        result=execute(p,BKY_TEE_GP_INVOKE,command,&local);
        if(!result.code && command==BKY_AUTH_VERIFY) {
            size_t bytes=p->call.operation.p[1].bytes;
            /* call validates the returned size against bounce capacity. */
            for(size_t i=0;i<bytes;i++)((uint8_t *)operation->p[1].buffer)[i]=p->bounce[i];
            operation->p[1].bytes=bytes;
        }
    }
    p->callback_active=0;return result;
}
static void close_session(void *context)
{
    struct bky_sec_auth_provider *p=context;
    /* Core calls this even after an invoke failed. Never close on uncertainty. */
    if(!enter(p))return;
    if(p->opened) {
        p->outcome.close_attempted=1;
        p->outcome.close_result=execute(p,BKY_TEE_GP_CLOSE,BKY_AUTH_INIT,NULL);
        if(!p->outcome.close_result.code && !p->outcome.quarantined) {
            p->outcome.close_complete=1;p->opened=0;p->session=0;
        } else if(!p->outcome.quarantined)quarantine(p,BKY_SEC_PROVIDER_EXCHANGE);
    }
    p->callback_active=0;
}
static void finalize(void *context)
{
    struct bky_sec_auth_provider *p=context;
    /* Local context only; does not free pages, reset transport or claim the
     * secure session disappeared. Diagnostic remains false when quarantined. */
    if(!p->active || p->callback_active || p->validating || p->outcome.quarantined)return;
    p->outcome.finalized=1;p->initialized=0;
}
enum bky_sec_auth_provider_fault bky_sec_auth_provider_init(
    struct bky_sec_auth_provider *p,const struct bky_sec_auth_provider_config *c)
{
    if(!p || !c || !c->owner_current || !c->read || !c->register_event ||
       !c->wait_event || !c->unregister_event || !c->memory || !c->queue || !c->ffa ||
       !c->io.current || !c->io.conduit_idle || !c->io.copy_to || !c->io.copy_from ||
       !c->io.release || !c->io.acquire || !c->generation || !c->identity.device ||
       !c->identity.thread || !c->identity.process || c->identity.uid || c->identity.session ||
       !c->max_steps || c->max_steps>256 || !c->ffa_budget || c->ffa_budget>16)
        return BKY_SEC_PROVIDER_ARGUMENT;
    *p=(struct bky_sec_auth_provider){0};p->config=*c;
    p->ops=(struct bky_auth_ops){p,read_image,initialize,open_session,invoke,close_session,finalize,owner};
    return BKY_SEC_PROVIDER_OK;
}
struct bky_sec_auth_provider_outcome bky_sec_auth_provider_load(
    struct bky_sec_auth_provider *p,uint64_t image_bytes,uint8_t *scratch,size_t scratch_bytes)
{
    struct bky_sec_auth_provider_outcome rejected={0};
    rejected.auth_status=BKY_AUTH_ARGUMENT;rejected.fault=BKY_SEC_PROVIDER_ARGUMENT;
    if(!p || !p->config.owner_current)return rejected;
    if(p->active || p->used) {
        rejected.auth_status=p->active?BKY_AUTH_BUSY:BKY_AUTH_NOT_READY;
        rejected.fault=BKY_SEC_PROVIDER_CONTRACT;return rejected;
    }
    p->active=1;p->used=1;
    p->outcome.auth_status=bky_sec_auth_load(&p->loader,&p->ops,p->config.generation,
        image_bytes,scratch,scratch_bytes);
    p->outcome.auth=p->loader.report;
    p->active=0;return p->outcome;
}
