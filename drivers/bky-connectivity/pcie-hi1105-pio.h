/* SPDX-License-Identifier: GPL-2.0-only
 * Hi1105/MP15 PIO bootstrap, following pcie_iatu_mp15.c / pcie_host.c.
 * Called only while RC0 link and CFG0 mapping are live. No DMA or bus master.
 */
#ifndef BKY_PCIE_HI1105_PIO_H
#define BKY_PCIE_HI1105_PIO_H
#include "pcie-jun-apb.h"
struct bky_pcie_pio_result {
    unsigned stage,revision,bar0_mask,bar2_mask,bar0_size,bar2_size;
    unsigned rom[16],rom_valid,restored,mismatches;
    unsigned retained;
};
static int bky_pcie_bar_size(const struct bky_pcie_apb_io *io,unsigned offset,
                             unsigned *mask,unsigned *size)
{
    unsigned lo=io->read(io->context,0xf8400000+offset),hi=0,mhi=~0u;
    unsigned type=(lo>>1)&3;
    if((lo&1) || (type!=0 && type!=2))return -51;
    if(type==2)hi=io->read(io->context,0xf8400004+offset);
    io->write(io->context,0xf8400000+offset,~0u);
    if(type==2)io->write(io->context,0xf8400004+offset,~0u);
    *mask=io->read(io->context,0xf8400000+offset);
    if(type==2)mhi=io->read(io->context,0xf8400004+offset);
    if(type==2)io->write(io->context,0xf8400004+offset,hi);
    io->write(io->context,0xf8400000+offset,lo);
    if(mhi!=~0u || !(*mask&~15u))return -51;
    *size=~(*mask&~15u)+1;
    return 0;
}
typedef int (*bky_pcie_pio_session)(const struct bky_pcie_apb_io *,void *);
static int bky_pcie_pio_run(const struct bky_pcie_apb_io *io,struct bky_pcie_pio_result *r,
                           bky_pcie_pio_session session,void *context)
{
    const unsigned ep=0xf8400000,rc=0xf8000000,out=0xf8300200;
    const unsigned bar0=0xf8800000,bar2=0xf9000000,in=0xf9000100;
    unsigned bars[6],out_old[7],in_old[7],rc_cmd,ep_cmd,bridge,changed=0,in_changed=0;
    int result=0;
    *r=(struct bky_pcie_pio_result){0};
    if(io->read(io->context,ep)!=0x110519e5 ||
       (io->read(io->context,0xee0a3400)&0x8020)!=0x8020)return -50;
    rc_cmd=io->read(io->context,rc+4)&0xffff;
    ep_cmd=io->read(io->context,ep+4)&0xffff;
    if((rc_cmd&7) || (ep_cmd&7))return -50;
    r->revision=io->read(io->context,ep+8)&255;
    // Actual MP15 5.00a uses BAR2 unrolled iATU; do not guess on older chips.
    if(r->revision!=2)return -52;
    bridge=io->read(io->context,rc+0x20);
    for(unsigned i=0;i<6;i++)bars[i]=io->read(io->context,ep+0x10+4*i);
    for(unsigned i=0;i<7;i++)out_old[i]=io->read(io->context,out+4*i);
    if(out_old[1]&0x80000000)return -50;
    r->stage=1;changed=1;
    result=bky_pcie_bar_size(io,0x10,&r->bar0_mask,&r->bar0_size);
    if(result)goto restore;
    result=bky_pcie_bar_size(io,0x18,&r->bar2_mask,&r->bar2_size);
    if(result)goto restore;
    if(r->bar0_size!=0x800000 || r->bar2_size!=0x4000){result=-53;goto restore;}
    if((bars[0]&6)==4)io->write(io->context,ep+0x14,0);
    if((bars[2]&6)==4)io->write(io->context,ep+0x1c,0);
    io->write(io->context,ep+0x10,bar0|(bars[0]&15));
    io->write(io->context,ep+0x18,bar2|(bars[2]&15));
    // Independent host outbound MEM window; CFG0 remains in region0.
    io->write(io->context,out+4,0);
    io->write(io->context,out+8,bar0);io->write(io->context,out+12,0);
    io->write(io->context,out+16,bar2+0x3fff);
    io->write(io->context,out+20,bar0);io->write(io->context,out+24,0);
    io->write(io->context,out,0);io->write(io->context,out+4,0x80000000);
    if(!(io->read(io->context,out+4)&0x80000000)){result=-54;goto restore;}
    // Type1 memory base/limit granularity1MiB. Write status half zero.
    io->write(io->context,rc+0x20,0xf900f880);
    io->write(io->context,rc+4,rc_cmd|2);
    io->write(io->context,ep+4,ep_cmd|2);
    if((io->read(io->context,rc+4)&7)!=2 ||
       (io->read(io->context,ep+4)&7)!=2 ||
       (io->read(io->context,ep+0x10)&~15u)!=bar0 ||
       (io->read(io->context,ep+0x18)&~15u)!=bar2){result=-55;goto restore;}
    r->stage=2;
    // Preserve ROM-initialized inbound region0 before one temporary mapping.
    for(unsigned i=0;i<7;i++)in_old[i]=io->read(io->context,in+4*i);
    if(in_old[0]==~0u || in_old[1]==~0u){result=-58;goto restore;}
    in_changed=1;
    io->write(io->context,in+4,0);
    io->write(io->context,in,0);
    io->write(io->context,in+8,bar0);io->write(io->context,in+12,0);
    io->write(io->context,in+16,bar0+0xfff);
    io->write(io->context,in+20,0);io->write(io->context,in+24,0);
    io->write(io->context,in+4,0x80000000);
    if(!(io->read(io->context,in+4)&0x80000000)){result=-56;goto restore;}
    r->stage=3;
    if((io->read(io->context,0xee0a3400)&0x8020)!=0x8020){result=-50;goto restore;}
    // Native DEV_VERSION_CPU_ADDR_PIOLT is 0x180, 64 bytes maximum.
    for(unsigned i=0;i<16;i++)r->rom[i]=io->read(io->context,bar0+0x180+4*i);
    r->rom_valid=r->rom[0]==0x31316948 && (r->rom[1]&0xffff)==0x3530; // Hi1105
    r->stage=4;
    if(!r->rom_valid)result=-57;
    else if(session) {
        result=session(io,context);
        if(result==BKY_PCIE_RETAINED){r->retained=1;return result;}
        if(result==-25)return result;
        if(!result)r->stage=5;
    }
restore:
    if(in_changed) {
        io->write(io->context,in+4,0);
        for(unsigned i=0;i<7;i++)if(i!=1)io->write(io->context,in+4*i,in_old[i]);
        io->write(io->context,in+4,in_old[1]);
        for(unsigned i=0;i<7;i++)if(io->read(io->context,in+4*i)!=in_old[i])r->mismatches++;
    }
    if(changed) {
        io->write(io->context,ep+4,ep_cmd);
        io->write(io->context,rc+4,rc_cmd);
        for(unsigned i=0;i<6;i++)io->write(io->context,ep+0x10+4*i,bars[i]);
        io->write(io->context,rc+0x20,bridge);
        io->write(io->context,out+4,0);
        for(unsigned i=0;i<7;i++)if(i!=1)io->write(io->context,out+4*i,out_old[i]);
        io->write(io->context,out+4,out_old[1]);
        for(unsigned i=0;i<6;i++)if(io->read(io->context,ep+0x10+4*i)!=bars[i])r->mismatches++;
        for(unsigned i=0;i<7;i++)if(io->read(io->context,out+4*i)!=out_old[i])r->mismatches++;
        if((io->read(io->context,ep+4)&0xffff)!=ep_cmd ||
           (io->read(io->context,rc+4)&0xffff)!=rc_cmd ||
           io->read(io->context,rc+0x20)!=bridge)r->mismatches++;
    }
    r->restored=r->mismatches==0;
    return r->restored?result:-25;
}
static inline int bky_pcie_pio_probe(const struct bky_pcie_apb_io *io,void *context)
{
    return bky_pcie_pio_run(io,context,0,0);
}
#endif
