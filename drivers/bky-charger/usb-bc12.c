/* SPDX-License-Identifier: GPL-2.0-only */
/* Port of chip-usb2-phy-t5.c bc12_detect_charger_type and board DT tables. */
#include "usb-bc12.h"
#include "bc12-board.h"
#define TABLE(name) Bky_bc12_##name,sizeof(Bky_bc12_##name)/sizeof(Bky_bc12_##name[0])
static int alive(struct bky_bc12_state *s,const struct bky_bc12_io *io)
{
    uint64_t now=io->now_us(io->context);
    if(now<s->start_us || now-s->start_us>1200000) {s->result=BKY_BC12_TIMEOUT;return 0;}
    if(io->service(io->context)<=0) {s->result=BKY_BC12_CANCELLED;return 0;}
    return 1;
}
static int rows(struct bky_bc12_state *s,const struct bky_bc12_io *io,const struct bky_bc12_row *r,size_t n,int teardown)
{
    for(size_t i=0;i<n;i++) {
        uint32_t value,before,after;
        if(!teardown && !alive(s,io))return 0;
        if(r[i].op!=2 || io->read(io->context,r[i].bank,r[i].offset,&before)<=0) {
            s->result=BKY_BC12_IO;return 0;
        }
        s->reads++;value=(before&~r[i].mask)|(r[i].value&r[i].mask);s->changed=1;s->writes++;
        if(io->write(io->context,r[i].bank,r[i].offset,value)<=0 ||
            io->read(io->context,r[i].bank,r[i].offset,&after)<=0) {s->result=BKY_BC12_IO;return 0;}
        s->reads++;
        if((after&r[i].mask)!=r[i].value) {s->result=BKY_BC12_VERIFY;return 0;}
        if(!teardown && !alive(s,io))return 0;
    }
    return 1;
}
static int test(struct bky_bc12_state *s,const struct bky_bc12_io *io,const struct bky_bc12_row *r,int *value)
{
    uint32_t actual;
    if(!alive(s,io))return 0;
    s->reads++;
    if(r->op!=3 || io->read(io->context,r->bank,r->offset,&actual)<=0) {s->result=BKY_BC12_IO;return 0;}
    *value=(actual&r->mask)==r->value;
    return alive(s,io);
}
static int wait(struct bky_bc12_state *s,const struct bky_bc12_io *io,unsigned us)
{
    /* Keep the shared supervisor/watchdogs serviceable during native delays. */
    while(us) {
        if(!alive(s,io))return 0;
        unsigned chunk=us>1000?1000:us;io->delay_us(io->context,chunk);us-=chunk;
    }
    return alive(s,io);
}
static int cleanup_phy(struct bky_bc12_state *s,const struct bky_bc12_io *io)
{
    int ok=1;
    if(s->changed) {
        /* A lost ACK can mean the circuit was enabled. Every deassertion
         * must be attempted, even after a prior bus error or charge veto. */
        if(!rows(s,io,TABLE(detect_dcd_fail),1))ok=0;
        if(!rows(s,io,TABLE(primary_detect_fail),1))ok=0;
        if(!rows(s,io,TABLE(secondary_detect_done),1))ok=0;
        if(!rows(s,io,TABLE(detect_close),1))ok=0;
    }
    s->cleanup_verified=(uint8_t)ok;
    if(ok) {io->release_usb(io->context);s->owned=0;}
    return ok;
}

enum bky_bc12_result bky_bc12_recover(struct bky_bc12_state *s)
{
    if(!s || !s->owned)return BKY_BC12_STATE;
    enum bky_bc12_result saved=s->result;
    int ok=cleanup_phy(s,&s->owner_io);
    s->result=saved;
    return ok?BKY_BC12_OK:BKY_BC12_CLEANUP;
}

enum bky_bc12_result bky_bc12_detect(struct bky_bc12_state *s,const struct bky_bc12_io *io)
{
    if(!s || !io || !io->acquire_usb || !io->release_usb || !io->read || !io->write ||
       !io->now_us || !io->delay_us || !io->service)return BKY_BC12_ARGUMENT;
    if(s->owned)return BKY_BC12_STATE;
    *s=(struct bky_bc12_state){0};
    if(io->acquire_usb(io->context)<=0)return s->result=BKY_BC12_OWNER;
    s->owned=1;s->owner_io=*io;
    s->start_us=io->now_us(io->context);int value=0;unsigned consecutive=0;
    enum bky_bc12_type type=BKY_BC12_UNKNOWN;
    if(!rows(s,io,TABLE(detect_dcd),0) || !wait(s,io,50000))goto cleanup;
    while(consecutive<10) {
        uint64_t now=io->now_us(io->context);
        if(now<s->start_us || now-s->start_us>=900000) {s->result=BKY_BC12_TIMEOUT;goto cleanup;}
        if(!test(s,io,Bky_bc12_check_fsvplus,&value))goto cleanup;
        s->dcd_samples++;consecutive=value?consecutive+1:0;
        if(!wait(s,io,10000))goto cleanup;
    }
    if(!rows(s,io,TABLE(detect_dcd_end),0) || !wait(s,io,2000) ||
       !rows(s,io,TABLE(primary_detect),0) || !wait(s,io,30000) ||
       !test(s,io,Bky_bc12_check_chrdet,&value))goto cleanup;
    if(!value) {type=BKY_BC12_SDP;goto cleanup;}
    if(!rows(s,io,TABLE(detect_sdp_stop),0) || !wait(s,io,2000) ||
       !rows(s,io,TABLE(secondary_detect),0) || !wait(s,io,30000) ||
       !test(s,io,Bky_bc12_check_chrdet,&value))goto cleanup;
    type=value?BKY_BC12_DCP:BKY_BC12_CDP;
cleanup:
    s->primary=s->result;
    s->result=cleanup_phy(s,io)?s->primary:BKY_BC12_CLEANUP;
    if(s->result==BKY_BC12_OK)s->type=type;
    s->completed_us=io->now_us(io->context);return s->result;
}
