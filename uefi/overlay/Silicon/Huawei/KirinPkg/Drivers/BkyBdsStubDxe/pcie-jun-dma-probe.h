/* SPDX-License-Identifier: GPL-2.0-only
 * Cold SMMUv3 command fetch + translated SID14/TBU connection diagnostic.
 * BME stays OFF. No endpoint DMA descriptors are published. Restore controls
 * only after disconnecting TBU and acknowledging stopped queue processing.
 */
#ifndef BKY_PCIE_JUN_DMA_PROBE_H
#define BKY_PCIE_JUN_DMA_PROBE_H
#include "pcie-jun-apb.h"
#include "pcie-jun-dma-tables.h"
struct bky_dma_io {
    struct bky_pcie_apb_io reg;
    void (*write64)(void *,unsigned,bky_dma_u64);
    void (*sync)(void *,void *,unsigned);
    int (*transfer)(void *,bky_dma_u64,unsigned,unsigned);
    unsigned retain;
};
struct bky_dma_probe_result {
    unsigned stage,queue_consumed,translation_enabled,tbu_connected,restored;
    unsigned lp_before,lp_after,cr0,cmd_cons,gerror,gerrorn,event_prod,tbu_ack;
    unsigned route_aw,route_ar,restore_error;
    unsigned queue_base[2],queue_prod,enable_ack;
    unsigned transfer_attempted;
    int transfer_result;
    unsigned restore_address,restore_observed;
    unsigned event_prod_latched;
    unsigned retained;
};
static unsigned bky_dma_read(const struct bky_dma_io *io,unsigned a)
{return io->reg.read(io->reg.context,a);}
static void bky_dma_write(const struct bky_dma_io *io,unsigned a,unsigned v)
{io->reg.write(io->reg.context,a,v);}
static bky_dma_u64 bky_dma_read64(const struct bky_dma_io *io,unsigned a)
{return (bky_dma_u64)bky_dma_read(io,a)|((bky_dma_u64)bky_dma_read(io,a+4)<<32);}
static int bky_dma_poll(const struct bky_dma_io *io,unsigned a,unsigned mask,unsigned expected)
{
    for(unsigned us=0;us<10000;us++) {
        unsigned v=bky_dma_read(io,a);
        if(v==~0u)return -91;
        if((v&mask)==expected)return 0;
        io->reg.delay_us(io->reg.context,1);
    }
    return -92;
}
static int bky_dma_gbpa(const struct bky_dma_io *io,unsigned value)
{
    int status=bky_dma_poll(io,0xee200044,0x80000000,0);
    if(status)return status;
    bky_dma_write(io,0xee200044,value|0x80000000);
    return bky_dma_poll(io,0xee200044,0x80000000,0);
}
static int bky_dma_probe(const struct bky_dma_io *io,struct bky_dma_tables *tables,
                         bky_dma_u64 table_pa,bky_dma_u64 pool_pa,struct bky_dma_probe_result *r)
{
    const unsigned base=0xee200000,tbu=0xee080000,router=0xee264610;
    const unsigned offsets[]={0x28,0x2c,0x88,0x98,0x9c,0x100a8,0x100ac};
    unsigned saved[7]={0},lp=0,ack=0,gbpa=0,old_tbu=0,clocks=0,config=0,connected=0,routed=0;
    bky_dma_u64 old_base[3]={0};int result=0;
    *r=(struct bky_dma_probe_result){0};
    result=bky_dma_build_tables(tables,table_pa,pool_pa);if(result)return result;
    bky_dma_u64 *cmd=tables->words+0x5000/8;
    cmd[0]=4;cmd[1]=31;cmd[2]=0x2046;cmd[4]=0x30;cmd[6]=0x2046;
    io->sync(io->reg.context,tables,BKY_DMA_TABLE_BYTES);
    // Verify live parent clocks/reset and BME=0 before any TCU modification.
    if((bky_dma_read(io,0xee262018)&0xc00)!=0xc00 ||
       (bky_dma_read(io,0xee262068)&0x28) ||
       (bky_dma_read(io,0xf8000004)&4) || (bky_dma_read(io,0xf8400004)&4))return -93;
    lp=bky_dma_read(io,base+0x30000);ack=bky_dma_read(io,base+0x30004);
    r->lp_before=lp;if(lp==~0u || ack==~0u)return -91;
    clocks=1;bky_dma_write(io,base+0x30000,lp|1);
    result=bky_dma_poll(io,base+0x30004,0x10,0x10);if(result)goto restore;
    r->stage=1;
    // Never replace an active/previously configured SMMU or connected TBU.
    r->cr0=bky_dma_read(io,base+0x20);
    old_tbu=bky_dma_read(io,tbu);r->tbu_ack=bky_dma_read(io,tbu+4);
    if(r->cr0 || bky_dma_read(io,base+0x24) ||
       bky_dma_read(io,base+0x50) || bky_dma_read(io,base+0x54) ||
       (old_tbu&1) || (r->tbu_ack&2)) {result=-94;goto restore;}
    if(bky_dma_read(io,base)!=0x142480a || bky_dma_read(io,base+4)!=0xd290186 ||
       bky_dma_read(io,base+0x14)!=0x12){result=-94;goto restore;}
    for(unsigned i=0;i<7;i++)saved[i]=bky_dma_read(io,base+offsets[i]);
    for(unsigned i=0;i<3;i++)old_base[i]=bky_dma_read64(io,base+0x80+i*0x10);
    for(unsigned i=0;i<7;i++)if(saved[i]){result=-94;goto restore;}
    for(unsigned i=0;i<3;i++)if(old_base[i]){result=-94;goto restore;}
    gbpa=bky_dma_read(io,base+0x44);
    r->gerror=bky_dma_read(io,base+0x60);r->gerrorn=bky_dma_read(io,base+0x64);
    if(gbpa==~0u || (gbpa&0x80000000) || (r->gerror^r->gerrorn)){result=-94;goto restore;}
    r->route_aw=bky_dma_read(io,router);r->route_ar=bky_dma_read(io,router+4);
    if(r->route_aw==~0u || r->route_ar==~0u ||
       ((r->route_aw&0xff00) && (r->route_aw&0xff00)!=0xe00) ||
       ((r->route_ar&0xff00) && (r->route_ar&0xff00)!=0xe00) ||
       ((r->route_aw|r->route_ar)&0xff)){result=-94;goto restore;}
    config=1;result=bky_dma_gbpa(io,gbpa|0x100000);if(result)goto restore;
    bky_dma_write(io,base+0x28,0);bky_dma_write(io,base+0x2c,6);
    io->write64(io->reg.context,base+0x80,table_pa|(1ull<<62));
    bky_dma_write(io,base+0x88,6); // linear 64-entry stream table
    io->write64(io->reg.context,base+0x90,(table_pa+0x5000+4)|(1ull<<62));
    bky_dma_write(io,base+0x98,0);bky_dma_write(io,base+0x9c,0);
    io->write64(io->reg.context,base+0xa0,(table_pa+0x6000+4)|(1ull<<62));
    bky_dma_write(io,base+0x100a8,0);bky_dma_write(io,base+0x100ac,0);
    // Native poweron enables command/event/translation interfaces before
    // publishing initial CFGI/TLBI commands. No device BME is enabled.
    bky_dma_write(io,base+0x20,13);result=bky_dma_poll(io,base+0x24,~0u,13);if(result)goto restore;
    r->translation_enabled=1;
    r->stage=2;bky_dma_write(io,base+0x98,4);
    result=bky_dma_poll(io,base+0x9c,~0u,4);
    r->cmd_cons=bky_dma_read(io,base+0x9c);
    r->queue_base[0]=bky_dma_read(io,base+0x90);r->queue_base[1]=bky_dma_read(io,base+0x94);
    r->queue_prod=bky_dma_read(io,base+0x98);r->enable_ack=bky_dma_read(io,base+0x24);
    r->gerror=bky_dma_read(io,base+0x60);r->gerrorn=bky_dma_read(io,base+0x64);
    if(result || (r->gerror^r->gerrorn)){if(!result)result=-95;goto restore;}
    r->queue_consumed=1;r->stage=3;
    routed=1;bky_dma_write(io,router,r->route_aw|0x1000e00);
    bky_dma_write(io,router+4,r->route_ar|0x1000e00);
    if(bky_dma_read(io,router)!=(r->route_aw|0x1000e00) ||
       bky_dma_read(io,router+4)!=(r->route_ar|0x1000e00)){result=-96;goto restore;}
    connected=1;bky_dma_write(io,tbu,(old_tbu&~0xff00u)|0x400f01);
    result=bky_dma_poll(io,tbu+4,3,3);r->tbu_ack=bky_dma_read(io,tbu+4);
    if(result || ((r->tbu_ack>>8)&255)<15){if(!result)result=-96;goto restore;}
    r->tbu_connected=1;r->stage=4;
    r->event_prod=bky_dma_read(io,base+0x100a8);
    r->gerror=bky_dma_read(io,base+0x60);r->gerrorn=bky_dma_read(io,base+0x64);
    if(r->event_prod || (r->gerror^r->gerrorn))result=-95;
    if(!result && io->transfer) {
        r->transfer_attempted=1;
        result=io->transfer(io->reg.context,pool_pa,BKY_DMA_POOL_BYTES,BKY_DMA_IOVA);
        r->transfer_result=result;
        /* Failed BME shutdown: keep translation, clocks and pages alive. */
        if(result==-124){r->restore_error=8;return -99;}
        r->event_prod=bky_dma_read(io,base+0x100a8);
        r->gerror=bky_dma_read(io,base+0x60);r->gerrorn=bky_dma_read(io,base+0x64);
    }
    if(!result && io->retain){r->retained=1;return BKY_PCIE_RETAINED;}
restore:
    if(connected) {
        bky_dma_write(io,tbu,old_tbu);
        if(bky_dma_poll(io,tbu+4,3,1)){r->restore_error=1;return -99;}
    }
    if(routed){bky_dma_write(io,router+4,r->route_ar);bky_dma_write(io,router,r->route_aw);}
    if(config) {
        bky_dma_write(io,base+0x20,0);
        if(bky_dma_poll(io,base+0x24,~0u,0)){r->restore_error=2;return -99;}
        for(unsigned i=0;i<3;i++)io->write64(io->reg.context,base+0x80+i*0x10,old_base[i]);
        // EVTQ_PROD is hardware-owned/read-only on the actual TCU. Its
        // latched count is retained after stopping queues, until reset.
        for(unsigned i=0;i<7;i++)if(i!=5)bky_dma_write(io,base+offsets[i],saved[i]);
        r->event_prod_latched=bky_dma_read(io,base+0x100a8);
        if(bky_dma_gbpa(io,gbpa)){r->restore_error=3;return -99;}
        for(unsigned i=0;i<3;i++)if(bky_dma_read64(io,base+0x80+i*0x10)!=old_base[i]){
            r->restore_error=4;r->restore_address=base+0x80+i*0x10;r->restore_observed=bky_dma_read(io,r->restore_address);
        }
        for(unsigned i=0;i<7;i++)if(i!=5 && bky_dma_read(io,base+offsets[i])!=saved[i]){
            r->restore_error=4;r->restore_address=base+offsets[i];r->restore_observed=bky_dma_read(io,r->restore_address);
        }
    }
    if(routed && (bky_dma_read(io,router)!=r->route_aw || bky_dma_read(io,router+4)!=r->route_ar))r->restore_error=5;
    if(connected && bky_dma_read(io,tbu)!=old_tbu)r->restore_error=6;
    if(clocks) {
        bky_dma_write(io,base+0x30000,lp);
        if(bky_dma_poll(io,base+0x30004,0x10,ack&0x10))r->restore_error=7;
        r->lp_after=bky_dma_read(io,base+0x30000);
        if(r->lp_after!=lp)r->restore_error=7;
    }
    r->restored=!r->restore_error;
    return r->restored?result:-99;
}
#endif
