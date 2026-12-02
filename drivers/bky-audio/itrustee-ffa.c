/* SPDX-License-Identifier: GPL-2.0-only */
#include "itrustee-ffa.h"
static const uint8_t itrustee_uuid[16]={
    0x48,0x61,0x78,0xe0,0xe7,0xf8,0x11,0xe3,
    0xbc,0x5e,0x00,0x02,0xa5,0xd5,0xc5,0x1b};
static int identity_valid(const struct bky_tee_ffa_identity *id)
{
    if(!id || !id->generation || id->source>=0x8000 ||
       id->destination<0x8000 || id->destination==0xffff)return 0;
    for(unsigned i=0;i<16;i++)if(id->partition_uuid[i]!=itrustee_uuid[i])return 0;
    return 1;
}
static enum bky_tee_ffa_status fault(struct bky_tee_ffa *f,
    enum bky_tee_ffa_status status)
{
    f->state=BKY_TEE_FFA_FAULT;
    /* No terminal response has proven secure-side quiescence. Keep outstanding
     * sticky even for transport/protocol errors; only external owner can reset. */
    return status;
}
enum bky_tee_ffa_status bky_tee_ffa_attach(struct bky_tee_ffa *f,
    const struct bky_tee_ffa_ops *ops,const struct bky_tee_ffa_identity *id)
{
    if(!f || !ops || !ops->current || !ops->call || !identity_valid(id))
        return BKY_TEE_FFA_ARGUMENT;
    if(!ops->current(ops->context,id))return BKY_TEE_FFA_NOT_CURRENT;
    struct bky_tee_ffa_ops saved=*ops;
    struct bky_tee_ffa_identity identity=*id;
    *f=(struct bky_tee_ffa){0};f->ops=saved;f->identity=identity;
    return BKY_TEE_FFA_OK;
}
enum bky_tee_ffa_status bky_tee_ffa_start(struct bky_tee_ffa *f,
    const uint32_t data[5],unsigned wait_secure)
{
    if(!f || !data || !f->ops.current || !f->ops.call || wait_secure>1 ||
       data[4]!=BKY_TEE_TSP_REQUEST)return BKY_TEE_FFA_ARGUMENT;
    if(f->active || f->request_outstanding)return BKY_TEE_FFA_BUSY;
    if(f->state==BKY_TEE_FFA_FAULT)return BKY_TEE_FFA_UNCERTAIN;
    uint32_t saved[5];
    for(unsigned i=0;i<5;i++)saved[i]=data[i];
    f->active=1;
    if(!f->ops.current(f->ops.context,&f->identity)) {
        f->active=0;return BKY_TEE_FFA_NOT_CURRENT;
    }
    for(unsigned i=0;i<8;i++)f->next[i]=0;
    f->next[0]=BKY_TEE_FFA_DIRECT_REQ;
    f->next[1]=((uint32_t)f->identity.source<<16)|f->identity.destination;
    for(unsigned i=0;i<5;i++)f->next[i+3]=saved[i];
    f->wait_secure=wait_secure;f->request_outstanding=1;
    f->state=BKY_TEE_FFA_ACTIVE;f->ffa_error=0;f->active=0;
    return BKY_TEE_FFA_OK;
}
enum bky_tee_ffa_status bky_tee_ffa_step(struct bky_tee_ffa *f,unsigned budget)
{
    uint32_t reply[8];
    enum bky_tee_ffa_status status=BKY_TEE_FFA_MORE;
    if(!f || !budget || !f->ops.current || !f->ops.call)return BKY_TEE_FFA_ARGUMENT;
    if(f->active)return BKY_TEE_FFA_BUSY;
    if(f->state==BKY_TEE_FFA_FAULT)return BKY_TEE_FFA_UNCERTAIN;
    if(!f->request_outstanding || (f->state!=BKY_TEE_FFA_ACTIVE &&
       f->state!=BKY_TEE_FFA_SUSPENDED))return BKY_TEE_FFA_ARGUMENT;
    f->active=1;
    while(budget--) {
        if(!f->ops.current(f->ops.context,&f->identity)) {
            status=fault(f,BKY_TEE_FFA_NOT_CURRENT);break;
        }
        for(unsigned i=0;i<8;i++)reply[i]=0;
        if(f->ops.call(f->ops.context,f->next,reply)!=0) {
            status=fault(f,BKY_TEE_FFA_TRANSPORT_ERROR);break;
        }
        if(!f->ops.current(f->ops.context,&f->identity)) {
            status=fault(f,BKY_TEE_FFA_NOT_CURRENT);break;
        }
        if(reply[0]==BKY_TEE_FFA_INTERRUPT) {
            /* FF-A interrupt target = destination endpoint and vCPU ID.
             * Preserve the exact returned execution context for FFA_RUN. */
            if((reply[1]>>16)!=f->identity.destination) {
                status=fault(f,BKY_TEE_FFA_PROTOCOL);break;
            }
            for(unsigned i=0;i<8;i++)f->next[i]=0;
            f->next[0]=BKY_TEE_FFA_RUN;f->next[1]=reply[1];
            f->state=BKY_TEE_FFA_SUSPENDED;continue;
        }
        if(reply[0]==BKY_TEE_FFA_ERROR) {
            f->ffa_error=(int32_t)reply[2];
            status=fault(f,BKY_TEE_FFA_SECURE_ERROR);break;
        }
        uint32_t pair=((uint32_t)f->identity.destination<<16)|f->identity.source;
        if(reply[0]!=BKY_TEE_FFA_DIRECT_RESP || reply[1]!=pair || reply[2]) {
            status=fault(f,BKY_TEE_FFA_PROTOCOL);break;
        }
        for(unsigned i=0;i<8;i++)f->response[i]=reply[i];
        if(f->wait_secure && reply[7]==BKY_TEE_TSP_REQUEST) {
            /* Vendor ffa_forward_call loops using the returned data fields.
             * Repackage the direct header; never redo the original request. */
            for(unsigned i=0;i<8;i++)f->next[i]=0;
            f->next[0]=BKY_TEE_FFA_DIRECT_REQ;
            f->next[1]=((uint32_t)f->identity.source<<16)|f->identity.destination;
            for(unsigned i=3;i<8;i++)f->next[i]=reply[i];
            f->state=BKY_TEE_FFA_ACTIVE;continue;
        }
        f->state=BKY_TEE_FFA_RESPONSE;f->request_outstanding=0;
        status=BKY_TEE_FFA_OK;break;
    }
    f->active=0;return status;
}
