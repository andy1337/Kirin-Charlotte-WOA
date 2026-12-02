/* SPDX-License-Identifier: GPL-2.0-only */
#include "itrustee-exchange.h"
#include "hifi-sec-auth-wire.h"
static uint32_t get(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static enum bky_tee_exchange_status leave(struct bky_tee_exchange *x,
    enum bky_tee_exchange_status result)
{
    x->active=0;return result;
}
static enum bky_tee_exchange_status fault(struct bky_tee_exchange *x)
{
    x->state=BKY_TEE_EXCHANGE_BROKEN;
    bky_tee_memory_uncertain(x->call->memory);
    return leave(x,BKY_TEE_EXCHANGE_FAULT);
}
static void schedule(struct bky_tee_exchange *x,uint32_t operation,
    uint32_t ta,uint32_t target)
{
    x->payload[0]=operation;x->payload[1]=x->thread;
    x->payload[2]=ta;x->payload[3]=target;x->payload[4]=BKY_TEE_TSP_REQUEST;
}
enum bky_tee_exchange_status bky_tee_exchange_begin(struct bky_tee_exchange *x,
    struct bky_tee_call *call,struct bky_tee_ffa *ffa)
{
    if(!x || !call || !ffa || call->state!=BKY_TEE_CALL_PREPARED ||
       !call->memory || !call->queue ||
       call->memory->generation!=call->queue->generation ||
       call->queue->generation!=ffa->identity.generation ||
       ffa->active || ffa->request_outstanding || ffa->state==BKY_TEE_FFA_FAULT)
        return BKY_TEE_EXCHANGE_ARGUMENT;
    uint32_t thread=get(call->command_wire+76);
    if(!thread)return BKY_TEE_EXCHANGE_ARGUMENT;
    *x=(struct bky_tee_exchange){0};x->call=call;x->ffa=ffa;x->thread=thread;
    x->state=BKY_TEE_EXCHANGE_SUBMIT;schedule(x,0,0,0);
    return BKY_TEE_EXCHANGE_OK;
}
static enum bky_tee_exchange_status poll(struct bky_tee_exchange *x)
{
    x->call_status=bky_tee_call_poll(x->call);
    switch(x->call_status) {
    case BKY_TEE_CALL_OK:x->state=BKY_TEE_EXCHANGE_DONE;return BKY_TEE_EXCHANGE_OK;
    case BKY_TEE_CALL_PENDING:x->state=BKY_TEE_EXCHANGE_AGENT_WORK;return BKY_TEE_EXCHANGE_AGENT;
    case BKY_TEE_CALL_WAIT:x->state=BKY_TEE_EXCHANGE_WAITING;return BKY_TEE_EXCHANGE_WAIT;
    default:return fault(x);
    }
}
enum bky_tee_exchange_status bky_tee_exchange_step(struct bky_tee_exchange *x,
    unsigned budget)
{
    if(!x || !budget || !x->call || !x->ffa)return BKY_TEE_EXCHANGE_ARGUMENT;
    if(x->active)return BKY_TEE_EXCHANGE_BUSY;
    if(x->state==BKY_TEE_EXCHANGE_BROKEN)return BKY_TEE_EXCHANGE_FAULT;
    if(x->state==BKY_TEE_EXCHANGE_DONE)return BKY_TEE_EXCHANGE_OK;
    if(x->state==BKY_TEE_EXCHANGE_AGENT_WORK)return BKY_TEE_EXCHANGE_AGENT;
    x->active=1;
    if(x->state==BKY_TEE_EXCHANGE_WAITING) {
        enum bky_tee_exchange_status status=poll(x);
        return leave(x,status);
    }
    if(x->state==BKY_TEE_EXCHANGE_SUBMIT) {
        x->call_status=bky_tee_call_submit(x->call);
        if(x->call_status==BKY_TEE_CALL_BUSY)return leave(x,BKY_TEE_EXCHANGE_MORE);
        if(x->call_status!=BKY_TEE_CALL_OK)return fault(x);
        x->state=BKY_TEE_EXCHANGE_KICK;
    }
    while(budget--) {
        if(x->state==BKY_TEE_EXCHANGE_KICK) {
            x->ffa_status=bky_tee_ffa_start(x->ffa,x->payload,0);
            if(x->ffa_status!=BKY_TEE_FFA_OK)return fault(x);
            x->state=BKY_TEE_EXCHANGE_FFA;
        }
        if(x->state!=BKY_TEE_EXCHANGE_FFA)return fault(x);
        x->ffa_status=bky_tee_ffa_step(x->ffa,1);
        if(x->ffa_status==BKY_TEE_FFA_MORE)continue;
        if(x->ffa_status!=BKY_TEE_FFA_OK)return fault(x);
        bky_sec_auth_ffa_reply(x->ffa->response+3,x->secure_reply);
        /* smc_out: ret, exit_reason, ta, target. TSP_CRASH is never a
         * completed GP command. Unknown vendor transport returns fail closed. */
        if(x->secure_reply[0]==UINT32_C(0xb200000b) ||
           (x->secure_reply[0]!=0 && x->secure_reply[0]!=UINT32_C(0xb2000009)))
            return fault(x);
        if(x->secure_reply[1]==1) {
            /* Mirror set_smc_send_arg after SMC_EXIT_PREEMPTED, preserving
             * secure scheduler ta/target. Queue slot/data are NOT republished. */
            schedule(x,1,x->secure_reply[2],x->secure_reply[3]);
            x->state=BKY_TEE_EXCHANGE_KICK;continue;
        }
        if(x->secure_reply[1]!=0)return fault(x);
        enum bky_tee_exchange_status status=poll(x);
        return leave(x,status);
    }
    return leave(x,BKY_TEE_EXCHANGE_MORE);
}
enum bky_tee_exchange_status bky_tee_exchange_wake(struct bky_tee_exchange *x)
{
    if(!x || !x->call || !x->ffa)return BKY_TEE_EXCHANGE_ARGUMENT;
    if(x->active)return BKY_TEE_EXCHANGE_BUSY;
    if(x->state!=BKY_TEE_EXCHANGE_WAITING)return BKY_TEE_EXCHANGE_ARGUMENT;
    x->active=1;
    enum bky_tee_exchange_status status=poll(x);
    if(status!=BKY_TEE_EXCHANGE_WAIT)return leave(x,status);
    /* Exact pending timer/notification source is still a platform gate. */
    schedule(x,1,0,x->secure_reply[3]);x->state=BKY_TEE_EXCHANGE_KICK;
    return leave(x,BKY_TEE_EXCHANGE_MORE);
}
enum bky_tee_exchange_status bky_tee_exchange_agent_done(struct bky_tee_exchange *x)
{
    if(!x || !x->call)return BKY_TEE_EXCHANGE_ARGUMENT;
    if(x->active)return BKY_TEE_EXCHANGE_BUSY;
    if(x->state!=BKY_TEE_EXCHANGE_AGENT_WORK)return BKY_TEE_EXCHANGE_ARGUMENT;
    x->active=1;x->call_status=bky_tee_call_resume(x->call);
    if(x->call_status==BKY_TEE_CALL_BUSY)return leave(x,BKY_TEE_EXCHANGE_MORE);
    if(x->call_status!=BKY_TEE_CALL_OK)return fault(x);
    schedule(x,0,0,0);x->state=BKY_TEE_EXCHANGE_KICK;
    return leave(x,BKY_TEE_EXCHANGE_MORE);
}
