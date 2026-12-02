/* SPDX-License-Identifier: GPL-2.0-only
 * PCIe FNPLL sequence adapted from Huawei pcie-jun.c (2020) and the PCIE0PLL
 * enable/lock/bypass ordering in clk-ppll.c. Only a cold, unowned PLL is tested.
 * No endpoint GPIO, DBI, PHY programming, SMMU, DMA or storage access.
 */
#ifndef BKY_PCIE_JUN_FNPLL_H
#define BKY_PCIE_JUN_FNPLL_H
#include "pcie-jun-apb.h"
static const unsigned bky_fnpll_config[][2]={
    {0x08,0x0000008a},{0x0c,0x0000000c},{0x10,0x000002be},
    {0x14,0},{0x18,0x00300000},{0x1c,0x026020a0},
    {0x24,0x00012abc},{0x28,0x03666e1f},{0x2c,0x6420030a},
    {0x30,0x5620153f},{0x34,0x2005b08e},{0x38,0x00003543},
    {0x3c,0},{0x40,0x00010000},{0x44,3},
    {0x48,0x000120ff},{0x4c,0x0080103f},{0x50,0x80800a0a},
    {0x54,0x8848d00f},{0x5c,0},{0x60,0x00100010},
    {0x64,0x0020a420},{0x68,0x01fe1fff},{0x6c,0x000ff102},{0x70,0}
};
struct bky_fnpll_result {
    unsigned gate_before,gate_after,reset_before,reset_after;
    unsigned control_before,control_after,fcw_before,fcw_after;
    unsigned lock_status,lock_us,locked,configured,saved,restored,restore_mismatches;
    unsigned phy_apb[2],phy_status;
    unsigned retained;
};
typedef int (*bky_fnpll_session)(const struct bky_pcie_apb_io *,void *);
static int bky_pcie_fnpll_run(const struct bky_pcie_apb_io *io,struct bky_fnpll_result *r,
                             bky_fnpll_session session,void *context)
{
    const unsigned crg=0xee262000u,pll=0xee263000u,phy=0xee0a0000u;
    unsigned saved[25],touched=0,clocks=0,resets=0,pll_touched=0;
    int result=0;
    if(!io || !io->read || !io->write || !io->delay_us || !r)return -1;
    *r=(struct bky_fnpll_result){0};
    r->gate_before=io->read(io->context,crg+0x18);
    r->reset_before=io->read(io->context,crg+0x68);
    r->control_before=io->read(io->context,crg+0x190);
    r->fcw_before=io->read(io->context,crg+0x194);
    // PCIE0PLL is shared with PCIe1: never reprogram a running PLL or host.
    if(r->gate_before==~0u || r->reset_before==~0u || r->control_before==~0u ||
       r->fcw_before==~0u || (r->gate_before&0x18) ||
       (r->reset_before&0x300)!=0x300 || (r->control_before&1))return 1;
    clocks=1;io->write(io->context,crg+0x10,0x18);
    if((io->read(io->context,crg+0x18)&0x18)!=0x18){result=-2;goto restore;}
    resets=1;io->write(io->context,crg+0x64,0x300);
    if(io->read(io->context,crg+0x68)&0x300){result=-3;goto restore;}
    io->delay_us(io->context,10);
    for(unsigned i=0;i<25;i++) {
        saved[i]=io->read(io->context,pll+bky_fnpll_config[i][0]);
        if(saved[i]==~0u){result=-4;goto restore;}
        r->saved++;
    }
    for(unsigned i=0;i<25;i++) {
        io->write(io->context,pll+bky_fnpll_config[i][0],bky_fnpll_config[i][1]);
        touched++;
    }
    r->configured=touched;io->delay_us(io->context,1);
    pll_touched=1;io->write(io->context,crg+0x190,2);
    io->write(io->context,crg+0x194,0x2ee00000); // vendor 100 MHz FCW
    io->delay_us(io->context,5);
    io->write(io->context,crg+0x190,io->read(io->context,crg+0x190)|1);
    // Hardware lock, not merely a successful register write, is acceptance.
    for(unsigned us=0;us<200;us++) {
        r->lock_status=io->read(io->context,crg+0x204);
        r->lock_us=us;
        if(r->lock_status==~0u){result=-7;goto restore;}
        if(r->lock_status&0x10){r->locked=1;break;}
        io->delay_us(io->context,1);
    }
    if(!r->locked){result=-5;goto restore;}
    io->write(io->context,crg+0x190,io->read(io->context,crg+0x190)&~2u);
    // APB-only initial PHY snapshot; leave POR, reset and init tables alone.
    r->phy_apb[0]=io->read(io->context,phy+0x2000);
    r->phy_apb[1]=io->read(io->context,phy+0x2004);
    r->phy_status=io->read(io->context,phy+0x1400);
    if(r->phy_apb[0]==~0u || r->phy_apb[1]==~0u || r->phy_status==~0u)result=-7;
    if(!result && session) {
        result=session(io,context);
        if(result==BKY_PCIE_RETAINED){r->retained=1;return result;}
        // A nested controller could not assert reset. Preserve its parent
        // PLL/APB clocks, too; report failure rather than cutting live clocks.
        if(result==-25)return result;
    }
restore:
    if(pll_touched) {
        unsigned c=io->read(io->context,crg+0x190);
        io->write(io->context,crg+0x190,c|2);
        io->write(io->context,crg+0x190,(c|2)&~1u);
    }
    while(touched) {
        touched--;io->write(io->context,pll+bky_fnpll_config[touched][0],saved[touched]);
    }
    if(pll_touched) {
        io->write(io->context,crg+0x194,r->fcw_before);
        io->write(io->context,crg+0x190,r->control_before);
    }
    for(unsigned i=0;i<r->saved;i++)
        if(io->read(io->context,pll+bky_fnpll_config[i][0])!=saved[i])r->restore_mismatches++;
    r->control_after=io->read(io->context,crg+0x190);
    r->fcw_after=io->read(io->context,crg+0x194);
    if(resets)io->write(io->context,crg+0x60,0x300);
    r->reset_after=io->read(io->context,crg+0x68);
    if((r->reset_after&0x300)!=0x300)return -6; // preserve clocks on failed reset
    if(clocks)io->write(io->context,crg+0x14,0x18);
    r->gate_after=io->read(io->context,crg+0x18);
    r->restored=r->gate_after==r->gate_before && r->reset_after==r->reset_before &&
        r->control_after==r->control_before && r->fcw_after==r->fcw_before && !r->restore_mismatches;
    return r->restored?result:-6;
}
static int bky_pcie_fnpll_probe(const struct bky_pcie_apb_io *io,struct bky_fnpll_result *r)
{
    return bky_pcie_fnpll_run(io,r,0,0);
}
#endif
