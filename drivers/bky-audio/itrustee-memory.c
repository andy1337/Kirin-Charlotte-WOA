/* SPDX-License-Identifier: GPL-2.0-only */
#include "itrustee-memory.h"

static enum bky_tee_memory_status enter(struct bky_tee_memory *m)
{
    if(!m || !m->ops.current || !m->ticket_counter)return BKY_TEE_MEMORY_ARGUMENT;
    if(m->active)return BKY_TEE_MEMORY_BUSY;
    m->active=1;
    if(!m->ops.current(m->ops.context,m->generation)) {
        m->active=0;return BKY_TEE_MEMORY_NOT_CURRENT;
    }
    return BKY_TEE_MEMORY_OK;
}
static enum bky_tee_memory_status done(struct bky_tee_memory *m,
    enum bky_tee_memory_status status)
{
    m->active=0;return status;
}
static int used(const struct bky_tee_memory *m,uint32_t page)
{
    return (m->allocated[page/32]>>(page%32))&1u;
}
static void mark(struct bky_tee_memory *m,uint32_t page,uint32_t pages,int set)
{
    for(uint32_t i=page;i<page+pages;i++) {
        uint32_t bit=UINT32_C(1)<<(i%32);
        if(set)m->allocated[i/32]|=bit;
        else m->allocated[i/32]&=~bit;
    }
}
static struct bky_tee_memory_lease *lease(struct bky_tee_memory *m,
    struct bky_tee_memory_token t)
{
    if(t.entry>=BKY_TEE_MEMORY_LEASES || t.generation!=m->generation || !t.ticket)
        return NULL;
    struct bky_tee_memory_lease *l=&m->leases[t.entry];
    return l->ticket==t.ticket && l->pages ? l : NULL;
}
enum bky_tee_memory_status bky_tee_memory_init(struct bky_tee_memory *m,
    const struct bky_tee_memory_ops *ops,uint64_t generation,uint64_t physical,
    uint64_t *tickets)
{
    if(!m || !ops || !ops->current || !ops->erase || !generation || !physical ||
       physical%4096 || physical>UINT64_MAX-BKY_TEE_MEMORY_POOL_BYTES || !tickets)
        return BKY_TEE_MEMORY_ARGUMENT;
    if(!ops->current(ops->context,generation))return BKY_TEE_MEMORY_NOT_CURRENT;
    struct bky_tee_memory_ops saved=*ops;
    *m=(struct bky_tee_memory){0};m->ops=saved;m->physical=physical;
    m->generation=generation;m->ticket_counter=tickets;
    return BKY_TEE_MEMORY_OK;
}
enum bky_tee_memory_status bky_tee_memory_begin_registration(struct bky_tee_memory *m)
{
    enum bky_tee_memory_status status=enter(m);
    if(status!=BKY_TEE_MEMORY_OK)return status;
    if(m->state!=BKY_TEE_MEMORY_LOCAL)return done(m,BKY_TEE_MEMORY_BAD_STATE);
    /* Registration must precede any lease allocation. */
    for(unsigned i=0;i<BKY_TEE_MEMORY_LEASES;i++)
        if(m->leases[i].pages)return done(m,BKY_TEE_MEMORY_BUSY);
    m->state=BKY_TEE_MEMORY_REGISTERING;
    return done(m,BKY_TEE_MEMORY_OK);
}
enum bky_tee_memory_status bky_tee_memory_registered(struct bky_tee_memory *m)
{
    enum bky_tee_memory_status status=enter(m);
    if(status!=BKY_TEE_MEMORY_OK)return status;
    if(m->state!=BKY_TEE_MEMORY_REGISTERING)return done(m,BKY_TEE_MEMORY_BAD_STATE);
    m->state=BKY_TEE_MEMORY_REGISTERED;
    return done(m,BKY_TEE_MEMORY_OK);
}
enum bky_tee_memory_status bky_tee_memory_alloc(struct bky_tee_memory *m,
    size_t bytes,struct bky_tee_memory_token *token,uint64_t *physical,uint32_t *offset)
{
    if(!token || !physical || !offset || !bytes || bytes>BKY_TEE_MEMORY_POOL_BYTES)
        return BKY_TEE_MEMORY_ARGUMENT;
    enum bky_tee_memory_status status=enter(m);
    if(status!=BKY_TEE_MEMORY_OK)return status;
    if(m->state!=BKY_TEE_MEMORY_REGISTERED)return done(m,BKY_TEE_MEMORY_BAD_STATE);
    if(*m->ticket_counter==UINT64_MAX)return done(m,BKY_TEE_MEMORY_BAD_STATE);
    unsigned entry;
    for(entry=0;entry<BKY_TEE_MEMORY_LEASES;entry++)if(!m->leases[entry].pages)break;
    if(entry==BKY_TEE_MEMORY_LEASES)return done(m,BKY_TEE_MEMORY_FULL);
    /* Match native get_order allocation granularity: buddy-sized page runs. */
    uint32_t pages=1,needed=((uint32_t)bytes+4095u)/4096u;
    while(pages<needed)pages*=2;
    for(uint32_t page=0;page<=BKY_TEE_MEMORY_PAGES-pages;page+=pages) {
        uint32_t n;
        for(n=0;n<pages;n++)if(used(m,page+n))break;
        if(n<pages)continue;
        mark(m,page,pages,1);
        uint64_t ticket=++*m->ticket_counter;
        m->leases[entry]=(struct bky_tee_memory_lease){ticket,page,pages,(uint32_t)bytes,0};
        /* erase may call back into this module: active rejects recursion. */
        if(!m->ops.erase(m->ops.context,page*4096,pages*4096) ||
           m->state!=BKY_TEE_MEMORY_REGISTERED ||
           !m->ops.current(m->ops.context,m->generation)) {
            m->state=BKY_TEE_MEMORY_UNCERTAIN;
            return done(m,BKY_TEE_MEMORY_BAD_STATE);
        }
        *token=(struct bky_tee_memory_token){m->generation,ticket,entry};
        *offset=page*4096;*physical=m->physical+*offset;
        return done(m,BKY_TEE_MEMORY_OK);
    }
    return done(m,BKY_TEE_MEMORY_FULL);
}
enum bky_tee_memory_status bky_tee_memory_pin(struct bky_tee_memory *m,
    struct bky_tee_memory_token token)
{
    enum bky_tee_memory_status status=enter(m);
    if(status!=BKY_TEE_MEMORY_OK)return status;
    if(m->state!=BKY_TEE_MEMORY_REGISTERED)return done(m,BKY_TEE_MEMORY_BAD_STATE);
    struct bky_tee_memory_lease *l=lease(m,token);
    if(!l)return done(m,BKY_TEE_MEMORY_STALE);
    if(l->in_flight)return done(m,BKY_TEE_MEMORY_BUSY);
    l->in_flight=1;return done(m,BKY_TEE_MEMORY_OK);
}
enum bky_tee_memory_status bky_tee_memory_complete(struct bky_tee_memory *m,
    struct bky_tee_memory_token token)
{
    enum bky_tee_memory_status status=enter(m);
    if(status!=BKY_TEE_MEMORY_OK)return status;
    if(m->state!=BKY_TEE_MEMORY_REGISTERED)return done(m,BKY_TEE_MEMORY_BAD_STATE);
    struct bky_tee_memory_lease *l=lease(m,token);
    if(!l)return done(m,BKY_TEE_MEMORY_STALE);
    if(!l->in_flight)return done(m,BKY_TEE_MEMORY_BAD_STATE);
    l->in_flight=0;return done(m,BKY_TEE_MEMORY_OK);
}
enum bky_tee_memory_status bky_tee_memory_free(struct bky_tee_memory *m,
    struct bky_tee_memory_token token)
{
    enum bky_tee_memory_status status=enter(m);
    if(status!=BKY_TEE_MEMORY_OK)return status;
    if(m->state!=BKY_TEE_MEMORY_REGISTERED)return done(m,BKY_TEE_MEMORY_BAD_STATE);
    struct bky_tee_memory_lease *l=lease(m,token);
    if(!l)return done(m,BKY_TEE_MEMORY_STALE);
    if(l->in_flight)return done(m,BKY_TEE_MEMORY_BUSY);
    if(!m->ops.erase(m->ops.context,l->page*4096,l->pages*4096) ||
       m->state!=BKY_TEE_MEMORY_REGISTERED ||
       !m->ops.current(m->ops.context,m->generation)) {
        m->state=BKY_TEE_MEMORY_UNCERTAIN;
        return done(m,BKY_TEE_MEMORY_BAD_STATE);
    }
    mark(m,l->page,l->pages,0);*l=(struct bky_tee_memory_lease){0};
    return done(m,BKY_TEE_MEMORY_OK);
}
void bky_tee_memory_uncertain(struct bky_tee_memory *m)
{
    /* Serialized local invalidation, no shared-memory access. It is sticky:
     * an owner/current boolean cannot revive registrations or finish leases. */
    if(m)m->state=BKY_TEE_MEMORY_UNCERTAIN;
}
int bky_tee_memory_disposable(const struct bky_tee_memory *m)
{
    if(!m || m->active || !m->ops.current ||
       m->state!=BKY_TEE_MEMORY_LOCAL)return 0;
    for(unsigned i=0;i<BKY_TEE_MEMORY_LEASES;i++)if(m->leases[i].pages)return 0;
    return 1;
}
