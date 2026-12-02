/* SPDX-License-Identifier: GPL-2.0-only
 * JUN RC0 + Hi1105 cold link and read-only PCI identity probe, adapted from
 * Huawei pcie-jun.c, pcie-kport.c and DesignWare host setup. Parent KPHY/FNPLL
 * must be ready; the combo/BFGX chip must already be powered by its owner.
 * Does not program SMMU, enable bus mastering, assign BARs or start any DMA.
 */
#ifndef BKY_PCIE_JUN_LINK_H
#define BKY_PCIE_JUN_LINK_H
#include "pcie-jun-kphy.h"
struct bky_link_result {
    unsigned stage,link_up,link_ms,state0,state4,state5,debug0,debug1;
    unsigned rc_id,rc_command,ep_id,ep_command,pcie_cap,link_status,atu_enabled;
    unsigned noc_before,noc_after,power_before,power_after,perst_before,perst_after;
    unsigned restored,mismatches;
    unsigned reset_before,reset_after,register_access_granted;
    unsigned retained;
};
static int bky_pcie_noc_state(const struct bky_pcie_apb_io *io,unsigned idle)
{
    io->write(io->context,0xffb81380,0x02000000|(idle?0x200:0));
    for(unsigned n=0;n<1000;n++) {
        unsigned v=io->read(io->context,0xffb81384);
        if(v==~0u)return -30;
        if((v&0x200)==(idle?0x200u:0))return 0;
        io->delay_us(io->context,1);
    }
    return -31;
}
static int bky_pcie_link_run(const struct bky_pcie_apb_io *io,struct bky_link_result *r,
                            bky_fnpll_session register_access,void *context,
                            bky_fnpll_session endpoint_session,void *endpoint_context)
{
    struct bky_kphy_journal j={0};
    const unsigned dbi=0xf8000000,apb=0xee0a3000,phy=0xee0a0000;
    const unsigned gpio=0xff806000,wlan=0xfb22e000,atu=0xf8300000;
    unsigned perst_ctrl=0,power_ctrl=0,pins=0,noc=0,atu_changed=0,ltssm=0;
    unsigned ctrl7=0,link_ctl2=0,speed_changed=0,old_atu[7]={0},atu_offsets[7]={0,4,8,12,16,20,24};
    unsigned resets=0;
    int result=0;
#define LSET(a,c,s) do {result=bky_kphy_set(io,&j,(a),(c),(s));if(result)goto restore;}while(0)
    *r=(struct bky_link_result){0};
    r->power_before=io->read(io->context,wlan+0xdc);
    r->perst_before=io->read(io->context,gpio+0xdc);
    r->noc_before=io->read(io->context,0xffb81384);
    r->reset_before=io->read(io->context,0xee262068);
    if(r->power_before==~0u || r->perst_before==~0u || r->noc_before==~0u || r->reset_before==~0u)return -30;
    if((r->power_before&0x4000) || (r->perst_before&0x4000) ||
       (r->perst_before&0x8020)!=0x8020 || (r->reset_before&0x28)!=0x28)return 1;
    power_ctrl=io->read(io->context,wlan+0x40);
    perst_ctrl=io->read(io->context,gpio+0x40);
    if(power_ctrl==~0u || perst_ctrl==~0u)return -30;
    r->stage=1;
    LSET(0xff8010b0,7,0);LSET(0xff8000b0,7,0);
    LSET(0xfb229760,7,0);LSET(0xfb228760,7,0);
    pins=1;
    io->write(io->context,gpio+4,0x40000000); // assert endpoint PERST
    io->write(io->context,gpio+0x40,0x00100010);
    io->write(io->context,wlan+4,0x40004000);
    io->write(io->context,wlan+0x40,0x00100010);
    io->delay_us(io->context,21000); // actual DT t_ref2perst min
    io->write(io->context,gpio+4,0x40004000);
    io->delay_us(io->context,7000); // actual DT t_perst2access min
    r->stage=2;
    LSET(apb+0x50,0x18000000,0x08000000); // native TP memory margin
    LSET(apb+0x5c,0x30000,0x10000); // native SP memory margin
    LSET(phy+0x209c,0,0x400); // RX termination
    // Native PHY TX equalisation calibration (no MAC/endpoint traffic).
    io->delay_us(io->context,350);
    if(io->read(io->context,phy+0xa78)&0x100) {
        LSET(phy+0x1550,~0u,0x10002f00);LSET(phy+0x1554,~0u,0x0b003400);
        LSET(phy+0x1558,~0u,0x3f00);LSET(phy+0x1b44,~0u,0x76000);
        LSET(phy+0x1408,~0u,0xf3f);
    } else {LSET(phy+0x1408,~0u,0xc2f);}
    // Native JUN sequence releases both TCU and TBU before leaving NoC idle.
    // No SMMU configuration or DMA transaction is performed by this probe.
    resets=1;io->write(io->context,0xee262064,0x28);
    if(io->read(io->context,0xee262068)&0x28){result=-40;goto restore;}
    noc=1;result=bky_pcie_noc_state(io,0);if(result)goto restore;
    LSET(apb+0x78,1,0); // native RC0 DBI split selection
    if(register_access) {
        result=register_access(io,context);
        if(result)goto restore;
    }
    r->register_access_granted=1;
    r->rc_id=io->read(io->context,dbi);
    r->rc_command=io->read(io->context,dbi+4);
    if((r->rc_id&0xffff)!=0x19e5 || r->rc_command==~0u){result=-32;goto restore;}
    // This diagnostic never takes ownership of a bus-master-enabled host.
    if(r->rc_command&4){result=-33;goto restore;}
    r->stage=3;
    LSET(dbi+0x710,0x3f0080,0x10020); // x1, DLL enabled, fast-link disabled
    LSET(dbi+0x80c,0x1f00,0x100);
    LSET(dbi+0x18,0xffffff,0x00010100); // primary0, secondary/subordinate1
    // Follow the actual capability list instead of assuming a PCIe offset.
    { unsigned cap=io->read(io->context,dbi+0x34)&0xfc;
      for(unsigned n=0;n<48 && cap>=0x40 && cap<=0xfc;n++) {
        unsigned h=io->read(io->context,dbi+cap);
        if(h==~0u)break;
        if((h&255)==0x10){r->pcie_cap=cap;break;}
        unsigned next=(h>>8)&0xfc;if(next==cap)break;cap=next;
      }
    }
    if(!r->pcie_cap){result=-34;goto restore;}
    link_ctl2=io->read(io->context,dbi+r->pcie_cap+0x30)&0xffff;
    speed_changed=1;
    io->write(io->context,dbi+r->pcie_cap+0x30,(link_ctl2&~15u)|1); // Gen1; status half zero
    ctrl7=io->read(io->context,apb+0x1c);ltssm=1;
    io->write(io->context,apb+0x1c,ctrl7|0x800);
    for(unsigned ms=0;ms<200;ms++) {
        r->state0=io->read(io->context,apb+0x400);r->link_ms=ms;
        if(r->state0==~0u){result=-30;goto restore;}
        if((r->state0&0x8020)==0x8020){r->link_up=1;break;}
        io->delay_us(io->context,1000);
    }
    r->state4=io->read(io->context,apb+0x410);r->state5=io->read(io->context,apb+0x414);
    r->debug0=io->read(io->context,dbi+0x728);r->debug1=io->read(io->context,dbi+0x72c);
    r->link_status=io->read(io->context,dbi+r->pcie_cap+0x10);
    if(!r->link_up){result=-35;goto restore;}
    r->stage=4;
    for(unsigned i=0;i<7;i++) {
        old_atu[i]=io->read(io->context,atu+atu_offsets[i]);
        if(old_atu[i]==~0u){result=-36;goto restore;}
    }
    if(old_atu[1]&0x80000000){result=-37;goto restore;}
    atu_changed=1;
    io->write(io->context,atu+4,0);
    io->write(io->context,atu+8,0xf8400000);io->write(io->context,atu+12,0);
    io->write(io->context,atu+16,0xf8400fff);
    io->write(io->context,atu+20,0x01000000);io->write(io->context,atu+24,0);
    io->write(io->context,atu,4);io->write(io->context,atu+4,0x80000000);
    for(unsigned us=0;us<100;us++) {
        unsigned v=io->read(io->context,atu+4);
        if(v!=~0u && (v&0x80000000)){r->atu_enabled=1;break;}
        io->delay_us(io->context,1);
    }
    if(!r->atu_enabled){result=-38;goto restore;}
    // Recheck link immediately before the only two outbound PCI config reads.
    if((io->read(io->context,apb+0x400)&0x8020)!=0x8020){result=-35;goto restore;}
    r->ep_id=io->read(io->context,0xf8400000);
    r->ep_command=io->read(io->context,0xf8400004);
    if(r->ep_id!=0x110519e5){result=-39;goto restore;}
    if(r->ep_command==~0u || (r->ep_command&4)){result=-33;goto restore;}
    r->stage=5;
    if(endpoint_session) {
        result=endpoint_session(io,endpoint_context);
        if(result==BKY_PCIE_RETAINED){r->retained=1;return result;}
        if(result==-25)return result; // retain clocks when child restoration fails
    }
restore:
    if(atu_changed) {
        io->write(io->context,atu+4,0);
        for(unsigned i=0;i<7;i++)if(i!=1)io->write(io->context,atu+atu_offsets[i],old_atu[i]);
        io->write(io->context,atu+4,old_atu[1]);
        for(unsigned i=0;i<7;i++)if(io->read(io->context,atu+atu_offsets[i])!=old_atu[i])r->mismatches++;
    }
    if(ltssm)io->write(io->context,apb+0x1c,ctrl7);
    if(pins){io->write(io->context,gpio+4,0x40000000);io->delay_us(io->context,10000);}
    if(speed_changed)io->write(io->context,dbi+r->pcie_cap+0x30,link_ctl2);
    while(j.count) {
        --j.count;io->write(io->context,j.address[j.count],j.value[j.count]);
        if(io->read(io->context,j.address[j.count])!=j.value[j.count])r->mismatches++;
    }
    if(noc && bky_pcie_noc_state(io,(r->noc_before&0x200)!=0))return -25;
    if(resets) {
        io->write(io->context,0xee262060,0x28);
        if((io->read(io->context,0xee262068)&0x28)!=0x28)return -25;
    }
    if(pins) {
        io->write(io->context,wlan+4,0x40000000|(r->power_before&0x4000));
        io->write(io->context,wlan+0x40,0x00100000|(power_ctrl&0x10));
        io->write(io->context,gpio+4,0x40000000|(r->perst_before&0x4000));
        io->write(io->context,gpio+0x40,0x00100000|(perst_ctrl&0x10));
    }
    r->power_after=io->read(io->context,wlan+0xdc);
    r->perst_after=io->read(io->context,gpio+0xdc);
    r->noc_after=io->read(io->context,0xffb81384);
    r->reset_after=io->read(io->context,0xee262068);
    r->restored=!r->mismatches && !((r->power_after^r->power_before)&0x4000) &&
        !((r->perst_after^r->perst_before)&0xc020) && !((r->noc_before^r->noc_after)&0x200) &&
        r->reset_before==r->reset_after;
    return r->restored?result:-25;
#undef LSET
}
#endif
