/* SPDX-License-Identifier: GPL-2.0-only */
#include "itrustee-queue.h"

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|
        ((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void put32(uint8_t *p,uint32_t value)
{
    p[0]=(uint8_t)value;p[1]=(uint8_t)(value>>8);
    p[2]=(uint8_t)(value>>16);p[3]=(uint8_t)(value>>24);
}
static enum bky_tee_queue_status enter(struct bky_tee_queue *q)
{
    if(!q || !q->generation || !q->io.current)return BKY_TEE_QUEUE_ARGUMENT;
    if(q->active)return BKY_TEE_QUEUE_BUSY;
    q->active=1;
    if(!q->io.current(q->io.context,q->generation)) {
        q->active=0;return BKY_TEE_QUEUE_NOT_CURRENT;
    }
    if(!q->io.try_lock(q->io.context)) {
        q->active=0;return BKY_TEE_QUEUE_BUSY;
    }
    q->io.acquire(q->io.context);
    /* Owner's shared-lock contract includes a stable reset generation. */
    if(!q->io.current(q->io.context,q->generation)) {
        q->io.unlock(q->io.context);q->active=0;
        return BKY_TEE_QUEUE_NOT_CURRENT;
    }
    return BKY_TEE_QUEUE_OK;
}
static void leave(struct bky_tee_queue *q)
{
    q->io.release(q->io.context);
    q->io.unlock(q->io.context);q->active=0;
}
static int valid_token(const struct bky_tee_queue *q,struct bky_tee_token t)
{
    return t.slot<BKY_TEE_SLOTS && t.generation==q->generation &&
        t.ticket && t.ticket==q->tickets[t.slot] &&
        q->states[t.slot]!=BKY_TEE_SLOT_FREE;
}
static uint32_t rd(struct bky_tee_queue *q,uint32_t offset)
{
    return q->io.read32(q->io.context,offset);
}
static void wr(struct bky_tee_queue *q,uint32_t offset,uint32_t value)
{
    q->io.write32(q->io.context,offset,value);
}

enum bky_tee_queue_status bky_tee_queue_attach(struct bky_tee_queue *q,
    const struct bky_tee_queue_io *io,uint64_t generation,uint64_t *ticket_counter)
{
    if(!q || !io || !generation || !ticket_counter ||
       !io->current || !io->try_lock ||
       !io->unlock || !io->read32 || !io->write32 || !io->copy_from ||
       !io->copy_to || !io->acquire || !io->release)return BKY_TEE_QUEUE_ARGUMENT;
    if(!io->current(io->context,generation))return BKY_TEE_QUEUE_NOT_CURRENT;
    struct bky_tee_queue_io saved_io=*io;
    *q=(struct bky_tee_queue){0};q->io=saved_io;q->generation=generation;
    q->ticket_counter=ticket_counter;
    return BKY_TEE_QUEUE_OK;
}

enum bky_tee_queue_status bky_tee_queue_reserve(struct bky_tee_queue *q,
    const uint8_t command[BKY_TEE_COMMAND_BYTES],struct bky_tee_token *token)
{
    enum bky_tee_queue_status status;
    uint32_t in,doing,out;
    if(!command || !token)return BKY_TEE_QUEUE_ARGUMENT;
    status=enter(q);if(status!=BKY_TEE_QUEUE_OK)return status;
    if(*q->ticket_counter==UINT64_MAX) {leave(q);return BKY_TEE_QUEUE_BAD_STATE;}
    in=rd(q,BKY_TEE_IN_BITMAP);doing=rd(q,BKY_TEE_DOING_BITMAP);
    out=rd(q,BKY_TEE_OUT_BITMAP);
    for(uint32_t i=0;i<BKY_TEE_SLOTS;i++) {
        uint32_t bit=UINT32_C(1)<<i;
        if((in&bit) || q->states[i]!=BKY_TEE_SLOT_FREE)continue;
        /* Never overwrite a slot whose shared state is inconsistent, even
         * when a stale/foreign output was not reserved through this object. */
        if((doing|out)&bit) {leave(q);return BKY_TEE_QUEUE_PROTOCOL;}
        uint8_t cmd[BKY_TEE_COMMAND_BYTES];
        for(unsigned j=0;j<sizeof(cmd);j++)cmd[j]=command[j];
        put32(cmd+BKY_TEE_COMMAND_EVENT,i);
        q->io.copy_to(q->io.context,BKY_TEE_IN_COMMANDS+i*BKY_TEE_COMMAND_BYTES,
            cmd,sizeof(cmd));
        q->io.release(q->io.context);
        /* These are the low 32 bits of the vendor uint64 bitmap. The
         * configured 18 slots fit; high halves/foreign bytes stay untouched. */
        wr(q,BKY_TEE_IN_BITMAP,in|bit);
        wr(q,BKY_TEE_DOING_BITMAP,doing|bit);
        q->states[i]=BKY_TEE_SLOT_RESERVED;
        q->tickets[i]=++*q->ticket_counter;
        *token=(struct bky_tee_token){q->generation,q->tickets[i],i};
        leave(q);return BKY_TEE_QUEUE_OK;
    }
    leave(q);return BKY_TEE_QUEUE_FULL;
}

enum bky_tee_queue_status bky_tee_queue_publish(struct bky_tee_queue *q,
    struct bky_tee_token token)
{
    enum bky_tee_queue_status status=enter(q);
    uint32_t bit,in,doing;
    if(status!=BKY_TEE_QUEUE_OK)return status;
    if(!valid_token(q,token)) {leave(q);return BKY_TEE_QUEUE_STALE;}
    if(q->states[token.slot]!=BKY_TEE_SLOT_RESERVED) {
        leave(q);return BKY_TEE_QUEUE_BAD_STATE;
    }
    bit=UINT32_C(1)<<token.slot;in=rd(q,BKY_TEE_IN_BITMAP);
    doing=rd(q,BKY_TEE_DOING_BITMAP);
    if(!(in&doing&bit) || (rd(q,BKY_TEE_OUT_BITMAP)&bit)) {
        leave(q);return BKY_TEE_QUEUE_PROTOCOL;
    }
    q->io.release(q->io.context);
    wr(q,BKY_TEE_DOING_BITMAP,doing&~bit);
    q->states[token.slot]=BKY_TEE_SLOT_SUBMITTED;
    leave(q);return BKY_TEE_QUEUE_OK;
}

enum bky_tee_queue_status bky_tee_queue_response(struct bky_tee_queue *q,
    struct bky_tee_token token,uint8_t response[BKY_TEE_COMMAND_BYTES])
{
    uint8_t result[BKY_TEE_COMMAND_BYTES];
    uint32_t in,doing,out,bit,code;
    enum bky_tee_queue_status status;
    if(!response)return BKY_TEE_QUEUE_ARGUMENT;
    status=enter(q);if(status!=BKY_TEE_QUEUE_OK)return status;
    if(!valid_token(q,token)) {leave(q);return BKY_TEE_QUEUE_STALE;}
    if(q->states[token.slot]!=BKY_TEE_SLOT_SUBMITTED) {
        leave(q);return BKY_TEE_QUEUE_BAD_STATE;
    }
    bit=UINT32_C(1)<<token.slot;out=rd(q,BKY_TEE_OUT_BITMAP);
    if(!(out&bit)) {leave(q);return BKY_TEE_QUEUE_WAIT;}
    in=rd(q,BKY_TEE_IN_BITMAP);doing=rd(q,BKY_TEE_DOING_BITMAP);
    q->io.acquire(q->io.context);
    q->io.copy_from(q->io.context,BKY_TEE_OUT_COMMANDS+
        token.slot*BKY_TEE_COMMAND_BYTES,result,sizeof(result));
    if(!(in&bit) || get32(result+BKY_TEE_COMMAND_EVENT)!=token.slot) {
        leave(q);return BKY_TEE_QUEUE_PROTOCOL;
    }
    code=get32(result+BKY_TEE_COMMAND_RET);
    if(code==BKY_TEE_PENDING || code==BKY_TEE_PENDING2) {
        if(!(doing&bit)) {leave(q);return BKY_TEE_QUEUE_PROTOCOL;}
        q->states[token.slot]=BKY_TEE_SLOT_PENDING;
        status=BKY_TEE_QUEUE_PENDING;
    } else {
        wr(q,BKY_TEE_IN_BITMAP,in&~bit);
        wr(q,BKY_TEE_DOING_BITMAP,doing&~bit);
        q->states[token.slot]=BKY_TEE_SLOT_FREE;
        status=BKY_TEE_QUEUE_OK;
    }
    wr(q,BKY_TEE_OUT_BITMAP,out&~bit);
    for(unsigned i=0;i<sizeof(result);i++)response[i]=result[i];
    leave(q);return status;
}

enum bky_tee_queue_status bky_tee_queue_resume(struct bky_tee_queue *q,
    struct bky_tee_token token)
{
    uint8_t cmd[BKY_TEE_COMMAND_BYTES];
    uint32_t bit,in,doing;
    enum bky_tee_queue_status status=enter(q);
    if(status!=BKY_TEE_QUEUE_OK)return status;
    if(!valid_token(q,token)) {leave(q);return BKY_TEE_QUEUE_STALE;}
    if(q->states[token.slot]!=BKY_TEE_SLOT_PENDING) {
        leave(q);return BKY_TEE_QUEUE_BAD_STATE;
    }
    bit=UINT32_C(1)<<token.slot;in=rd(q,BKY_TEE_IN_BITMAP);
    doing=rd(q,BKY_TEE_DOING_BITMAP);
    if(!(in&doing&bit) || (rd(q,BKY_TEE_OUT_BITMAP)&bit)) {
        leave(q);return BKY_TEE_QUEUE_PROTOCOL;
    }
    q->io.copy_from(q->io.context,BKY_TEE_OUT_COMMANDS+
        token.slot*BKY_TEE_COMMAND_BYTES,cmd,sizeof(cmd));
    if(get32(cmd+BKY_TEE_COMMAND_EVENT)!=token.slot) {
        leave(q);return BKY_TEE_QUEUE_PROTOCOL;
    }
    q->io.copy_to(q->io.context,BKY_TEE_IN_COMMANDS+
        token.slot*BKY_TEE_COMMAND_BYTES,cmd,sizeof(cmd));
    q->io.release(q->io.context);
    wr(q,BKY_TEE_DOING_BITMAP,doing&~bit);
    q->states[token.slot]=BKY_TEE_SLOT_SUBMITTED;
    leave(q);return BKY_TEE_QUEUE_OK;
}
