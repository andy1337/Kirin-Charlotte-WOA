/* SPDX-License-Identifier: GPL-2.0-only */
#include "itrustee-call.h"
static uint32_t get(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void detach_prepublication(struct bky_tee_call *c)
{
    /* No queue slot can reference these copied/local descriptors yet. */
    for(unsigned i=0;i<4;i++) {
        unsigned type=(c->operation.types>>(4*i))&15u;
        if(type==5 || type==7)c->operation.p[i].buffer=NULL;
    }
}
static void detach_inputs(struct bky_tee_call *c)
{
    for(unsigned i=0;i<4;i++)if(((c->operation.types>>(4*i))&15u)==5)
        c->operation.p[i].buffer=NULL;
}
void bky_tee_call_init(struct bky_tee_call *c)
{
    if(c)*c=(struct bky_tee_call){0};
}
static enum bky_tee_call_status leave(struct bky_tee_call *c,
    enum bky_tee_call_status status)
{
    /* Inputs are copied before return. Keep type-7 output pointers while an
     * asynchronous call can still copy back, including uncertain faults. */
    detach_inputs(c);
    c->active=0;return status;
}
static int current(const struct bky_tee_call *c)
{
    return c->memory->generation==c->queue->generation &&
        c->memory->state==BKY_TEE_MEMORY_REGISTERED &&
        c->io.current(c->io.context,c->memory->generation);
}
static enum bky_tee_call_status fault(struct bky_tee_call *c,
    enum bky_tee_call_status status)
{
    c->state=BKY_TEE_CALL_FAULT;
    bky_tee_memory_uncertain(c->memory);
    return leave(c,status);
}
/* Only pre-publication rollback or validated terminal cleanup may call here. */
static int release_buffers(struct bky_tee_call *c)
{
    for(unsigned n=5;n>0;n--) {
        struct bky_tee_call_buffer *b=&c->buffers[n-1];
        if(!b->allocated)continue;
        if(b->pinned) {
            if(bky_tee_memory_complete(c->memory,b->lease)!=BKY_TEE_MEMORY_OK)return 0;
            b->pinned=0;
        }
        if(bky_tee_memory_free(c->memory,b->lease)!=BKY_TEE_MEMORY_OK)return 0;
        b->allocated=0;
    }
    return 1;
}
static int alloc_buffer(struct bky_tee_call *c,unsigned index,size_t bytes)
{
    struct bky_tee_call_buffer *b=&c->buffers[index];
    uint64_t physical;uint32_t offset;
    if(bky_tee_memory_alloc(c->memory,bytes,&b->lease,&physical,&offset)!=BKY_TEE_MEMORY_OK)
        return 0;
    b->span=(struct bky_auth_pool_span){physical,(uint32_t)bytes};
    b->offset=offset;b->allocated=1;return 1;
}
static enum bky_tee_call_status prepare(struct bky_tee_call *c,
    struct bky_tee_memory *memory,struct bky_tee_queue *queue,
    const struct bky_tee_call_io *io,const struct bky_tee_gp_identity *identity,
    enum bky_tee_gp_action action,enum bky_auth_command command,
    const struct bky_auth_operation *operation)
{
    struct bky_auth_pool_span params[4]={{0}};
    uint8_t op_wire[BKY_AUTH_OPERATION_WIRE_BYTES];
    enum bky_tee_call_status status=BKY_TEE_CALL_MEMORY;
    if(!c)return BKY_TEE_CALL_ARGUMENT;
    if(c->active)return BKY_TEE_CALL_BUSY;
    if(c->state!=BKY_TEE_CALL_EMPTY)return BKY_TEE_CALL_BAD_STATE;
    if(!memory || !queue || !io || !io->current || !io->conduit_idle ||
       !io->copy_to || !io->copy_from || !io->release || !io->acquire ||
       !identity || !operation ||
       (action==BKY_TEE_GP_INVOKE && !bky_sec_auth_operation_valid(command,operation)))
        return BKY_TEE_CALL_ARGUMENT;
    c->memory=memory;c->queue=queue;c->io=*io;c->operation=*operation;
    c->command=command;c->action=action;
    c->active=1;
    if(!current(c) || !io->conduit_idle(io->context)) {
        detach_prepublication(c);
        return leave(c,BKY_TEE_CALL_NOT_CURRENT);
    }
    for(unsigned i=0;i<4;i++) {
        unsigned type=(operation->types>>(4*i))&15u;
        if(type!=5 && type!=7)continue;
        if(!alloc_buffer(c,i,operation->p[i].bytes))goto rollback;
        params[i]=c->buffers[i].span;
        if(!io->copy_to(io->context,c->buffers[i].offset,operation->p[i].buffer,
           operation->p[i].bytes)) {status=BKY_TEE_CALL_IO;goto rollback;}
    }
    if(action!=BKY_TEE_GP_CLOSE && !alloc_buffer(c,4,sizeof(op_wire)))goto rollback;
    struct bky_auth_pool_span pool={memory->physical,BKY_TEE_MEMORY_POOL_BYTES};
    int encoded=1;
    if(action==BKY_TEE_GP_INVOKE)
        encoded=bky_sec_auth_encode_operation(op_wire,command,operation,pool,params);
    else if(action==BKY_TEE_GP_OPEN)
        encoded=bky_tee_gp_open_operation(op_wire,pool,params[2],params[3]);
    if(!encoded || !bky_tee_gp_command(c->command_wire,action,
       action==BKY_TEE_GP_INVOKE?(unsigned)command:0,identity,
       pool,c->buffers[4].span)) {status=BKY_TEE_CALL_ARGUMENT;goto rollback;}
    if(action!=BKY_TEE_GP_CLOSE &&
       !io->copy_to(io->context,c->buffers[4].offset,op_wire,sizeof(op_wire))) {
        status=BKY_TEE_CALL_IO;goto rollback;
    }
    io->release(io->context);
    if(!current(c)) {status=BKY_TEE_CALL_NOT_CURRENT;goto rollback;}
    for(unsigned i=0;i<5;i++)if(c->buffers[i].allocated) {
        if(bky_tee_memory_pin(memory,c->buffers[i].lease)!=BKY_TEE_MEMORY_OK)goto rollback;
        c->buffers[i].pinned=1;
    }
    /* Input bytes are copied; avoid retaining pointers to temporary OpenSession
     * root/package stack buffers across this asynchronous queue lifetime. */
    for(unsigned i=0;i<4;i++)if(((operation->types>>(4*i))&15u)==5)
        c->operation.p[i].buffer=NULL;
    c->state=BKY_TEE_CALL_PREPARED;return leave(c,BKY_TEE_CALL_OK);
rollback:
    /* No queue reservation exists yet; secure world has never been handed
     * any command referencing these leases. Detach every copied memref before
     * returning, while uncertainty still preserves the leases. */
    if(!release_buffers(c)) {
        detach_prepublication(c);
        return fault(c,status);
    }
    detach_prepublication(c);
    c->state=BKY_TEE_CALL_FAULT;
    return leave(c,status);
}
enum bky_tee_call_status bky_tee_call_prepare(struct bky_tee_call *c,
    struct bky_tee_memory *memory,struct bky_tee_queue *queue,
    const struct bky_tee_call_io *io,const struct bky_tee_gp_identity *identity,
    enum bky_auth_command command,const struct bky_auth_operation *operation)
{
    return prepare(c,memory,queue,io,identity,BKY_TEE_GP_INVOKE,command,operation);
}
enum bky_tee_call_status bky_tee_call_prepare_open(struct bky_tee_call *c,
    struct bky_tee_memory *memory,struct bky_tee_queue *queue,
    const struct bky_tee_call_io *io,const struct bky_tee_gp_identity *identity)
{
    uint32_t root=0;char package[]="sec_auth";
    struct bky_auth_operation op={0};op.started=1;op.types=0x5500;
    op.p[2].buffer=&root;op.p[2].bytes=sizeof(root);
    op.p[3].buffer=package;op.p[3].bytes=sizeof(package);
    return prepare(c,memory,queue,io,identity,BKY_TEE_GP_OPEN,BKY_AUTH_INIT,&op);
}
enum bky_tee_call_status bky_tee_call_prepare_close(struct bky_tee_call *c,
    struct bky_tee_memory *memory,struct bky_tee_queue *queue,
    const struct bky_tee_call_io *io,const struct bky_tee_gp_identity *identity)
{
    struct bky_auth_operation op={0};
    return prepare(c,memory,queue,io,identity,BKY_TEE_GP_CLOSE,BKY_AUTH_INIT,&op);
}
enum bky_tee_call_status bky_tee_call_submit(struct bky_tee_call *c)
{
    if(!c)return BKY_TEE_CALL_ARGUMENT;
    if(c->active)return BKY_TEE_CALL_BUSY;
    if(c->state!=BKY_TEE_CALL_PREPARED)return BKY_TEE_CALL_BAD_STATE;
    c->active=1;
    if(!current(c))return fault(c,BKY_TEE_CALL_NOT_CURRENT);
    if(!c->io.conduit_idle(c->io.context))return leave(c,BKY_TEE_CALL_BUSY);
    enum bky_tee_queue_status s=bky_tee_queue_reserve(c->queue,c->command_wire,&c->queue_token);
    if(s==BKY_TEE_QUEUE_BUSY || s==BKY_TEE_QUEUE_FULL)return leave(c,BKY_TEE_CALL_BUSY);
    if(s!=BKY_TEE_QUEUE_OK)return fault(c,BKY_TEE_CALL_QUEUE);
    /* From reservation onward never release on publication/doorbell error:
     * secure world can see the slot and may hold its pointers. */
    s=bky_tee_queue_publish(c->queue,c->queue_token);
    if(s!=BKY_TEE_QUEUE_OK)return fault(c,BKY_TEE_CALL_QUEUE);
    c->state=BKY_TEE_CALL_PUBLISHED;return leave(c,BKY_TEE_CALL_OK);
}
enum bky_tee_call_status bky_tee_call_poll(struct bky_tee_call *c)
{
    uint8_t reply[BKY_TEE_COMMAND_BYTES],op[BKY_AUTH_OPERATION_WIRE_BYTES];
    if(!c)return BKY_TEE_CALL_ARGUMENT;
    if(c->active)return BKY_TEE_CALL_BUSY;
    if(c->state!=BKY_TEE_CALL_PUBLISHED)return BKY_TEE_CALL_BAD_STATE;
    c->active=1;
    if(!current(c))return fault(c,BKY_TEE_CALL_NOT_CURRENT);
    if(!c->io.conduit_idle(c->io.context))return leave(c,BKY_TEE_CALL_WAIT);
    enum bky_tee_queue_status s=bky_tee_queue_response(c->queue,c->queue_token,reply);
    if(s==BKY_TEE_QUEUE_BUSY || s==BKY_TEE_QUEUE_WAIT)return leave(c,BKY_TEE_CALL_WAIT);
    if(s!=BKY_TEE_QUEUE_OK && s!=BKY_TEE_QUEUE_PENDING)return fault(c,BKY_TEE_CALL_QUEUE);
    if(!bky_tee_gp_response(c->command_wire,reply,c->queue_token.slot,&c->result))
        return fault(c,BKY_TEE_CALL_PROTOCOL);
    if(s==BKY_TEE_QUEUE_PENDING) {
        c->state=BKY_TEE_CALL_AGENT;return leave(c,BKY_TEE_CALL_PENDING);
    }
    /* Both the queue terminal response and an idle secure conduit are known.
     * Failure code still needs cleanup, but must not copy untrusted outputs. */
    if(!c->result.code && c->action!=BKY_TEE_GP_CLOSE) {
        c->io.acquire(c->io.context);
        if(!c->io.copy_from(c->io.context,c->buffers[4].offset,op,sizeof(op)))
            return fault(c,BKY_TEE_CALL_IO);
        if(get(op)!=c->operation.types)return fault(c,BKY_TEE_CALL_PROTOCOL);
        for(unsigned i=0;i<4;i++) {
            unsigned type=(c->operation.types>>(4*i))&15u;
            if(type!=7)continue;
            size_t bytes=get(op+8+8*i);
            const struct bky_tee_call_buffer *b=&c->buffers[i];
            uint64_t physical=get(op+4+8*i)|((uint64_t)get(op+36+4*i)<<32);
            if(physical!=b->span.physical || bytes>c->operation.p[i].bytes)
                return fault(c,BKY_TEE_CALL_PROTOCOL);
            if(!c->io.copy_from(c->io.context,b->offset,c->operation.p[i].buffer,bytes))
                return fault(c,BKY_TEE_CALL_IO);
            c->operation.p[i].bytes=bytes;
        }
    }
    if(!release_buffers(c))return fault(c,BKY_TEE_CALL_MEMORY);
    /* Terminal copyback (or terminal secure error) is complete; bytes have
     * already reached the caller/bounce, so no borrowed output remains. */
    detach_prepublication(c);
    c->state=BKY_TEE_CALL_DONE;return leave(c,BKY_TEE_CALL_OK);
}
enum bky_tee_call_status bky_tee_call_resume(struct bky_tee_call *c)
{
    if(!c)return BKY_TEE_CALL_ARGUMENT;
    if(c->active)return BKY_TEE_CALL_BUSY;
    if(c->state!=BKY_TEE_CALL_AGENT)return BKY_TEE_CALL_BAD_STATE;
    c->active=1;
    if(!current(c))return fault(c,BKY_TEE_CALL_NOT_CURRENT);
    if(!c->io.conduit_idle(c->io.context))return leave(c,BKY_TEE_CALL_BUSY);
    enum bky_tee_queue_status s=bky_tee_queue_resume(c->queue,c->queue_token);
    if(s==BKY_TEE_QUEUE_BUSY)return leave(c,BKY_TEE_CALL_BUSY);
    if(s!=BKY_TEE_QUEUE_OK)return fault(c,BKY_TEE_CALL_QUEUE);
    c->state=BKY_TEE_CALL_PUBLISHED;return leave(c,BKY_TEE_CALL_OK);
}
