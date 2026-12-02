/* SPDX-License-Identifier: GPL-2.0-only
 * Huawei JUN/KPHY v1 (version0) cold PHY probe. Vendor ordered analogue table
 * from pcie-kport-phy-kphy.c, clock/reset logic from pcie-jun.c/common.c.
 * Runs inside a locked FNPLL session; leaves endpoint power/PERST pads, NoC,
 * DBI, SMMU and DMA untouched. All acquired register state is restored.
 */
#ifndef BKY_PCIE_JUN_KPHY_H
#define BKY_PCIE_JUN_KPHY_H
#include "pcie-jun-fnpll.h"
static const unsigned bky_kphy_v1[][2]={
    {0xb78,0},{0x1b24,1},{0x1b68,0},{0xac8,0x10000},
    {0xb0c,0x800400ff},{0x1b18,0xf},{0x1b5c,0x600},
    {0x152c,0xee001b7f},{0x1540,0xe151000},{0x1a14,0x41001f},
    {0x15b4,0x4200},{0x1a1c,0x400001b},{0x1534,0x201f0010},
    {0x1534,0x201f0030},{0x1a18,0x4000f99},{0x1a20,0x11295},
    {0x1564,0x25609104},{0x1548,0x10053},{0x1530,0x23900020},
    {0x1530,0x26100030},{0x1a04,0x18f744},{0x15a0,0x4e150},
    {0x1524,0x4430104},{0xa70,0xe66177},{0xa84,0x136e1},
    {0xa40,0x26200780},{0xa9c,0xbb},{0x1518,0x1f}
};
struct bky_kphy_result {
    unsigned stage,table_writes,ready,ready_us,pcs,pipe,pll;
    unsigned gate_before,gate_after,reset_before,reset_after;
    unsigned aux_before,aux_after,aux_mux,restored,mismatches;
    unsigned retained;
};
/* A journal records every old value, including duplicate table addresses.
 * Reverse replay restores the original value after intermediate overwrites. */
struct bky_kphy_journal { unsigned address[64],value[64],count; };
static int bky_kphy_set(const struct bky_pcie_apb_io *io,struct bky_kphy_journal *j,
                        unsigned address,unsigned clear,unsigned set)
{
    unsigned old=io->read(io->context,address);
    if(old==~0u || j->count==64)return -20;
    j->address[j->count]=address;j->value[j->count++]=old;
    io->write(io->context,address,(old&~clear)|set);
    return 0;
}
static int bky_pcie_kphy_run(const struct bky_pcie_apb_io *io,struct bky_kphy_result *r,
                           bky_fnpll_session after_ready,void *context)
{
    struct bky_kphy_journal j={0};
    const unsigned crg=0xee262000,phy=0xee0a0000,apb=0xee0a3000,sys=0xfb21b000;
    unsigned reset_mask=0x90,clock_mask=0xc26,aux_mask=0x80100;
    unsigned resets=0,clocks=0,aux=0;
    int result=0;
#define KSET(a,c,s) do {result=bky_kphy_set(io,&j,(a),(c),(s));if(result)goto restore;}while(0)
    *r=(struct bky_kphy_result){0};
    r->gate_before=io->read(io->context,crg+0x18);
    r->reset_before=io->read(io->context,crg+0x68);
    r->aux_before=io->read(io->context,sys+0x178);
    r->aux_mux=io->read(io->context,sys+0x288);
    if(r->gate_before==~0u || r->reset_before==~0u || r->aux_before==~0u ||
       r->aux_mux==~0u)return -20;
    // Only cold controller; do not take ownership of an active PCIe bus.
    if((r->gate_before&(clock_mask|0xc0)) || !(r->reset_before&0x80))return 1;
    r->stage=1;
    resets=1;io->write(io->context,crg+0x64,0x10); // asynchronous APB/AXI bridge
    KSET(apb+0x64,0x7e,0x6c); // vendor48ms AXI timeout
    KSET(phy+0x2004,0,2); // PHY POR release; controller remains in reset
    KSET(apb+0x58,1,0);KSET(apb+0x1c,0,0x400);
    KSET(apb,0xf0000000,0x40000000); // RC device type
    KSET(apb+0x30,0xd,2); // PERST output held low, pads are not remuxed
    KSET(phy+0x2004,0x80000,0x20000); // native hardware PHY/lane reset control
    KSET(phy+0x2000,0x4000,0); // FNPLL rather than CIO pad
    // Native ref/io clock control: CLKREQ driven, RC output, no input.
    KSET(crg+0x300,0x30000a43,0x08000000);
    KSET(apb+0x54,0x60000,0);
    clocks=1;io->write(io->context,crg+0x10,clock_mask);
    if((io->read(io->context,crg+0x18)&clock_mask)!=clock_mask){result=-21;goto restore;}
    // AUX inherited parent is logged; do not alter a mux shared with PCIe1.
    aux=1;io->write(io->context,sys+0x170,aux_mask);
    if((io->read(io->context,sys+0x178)&aux_mask)!=aux_mask){result=-22;goto restore;}
    r->stage=2;
    for(unsigned i=0;i<sizeof(bky_kphy_v1)/sizeof(bky_kphy_v1[0]);i++) {
        KSET(phy+bky_kphy_v1[i][0],~0u,bky_kphy_v1[i][1]);r->table_writes++;
    }
    KSET(apb+0x30,0,4);io->delay_us(io->context,10);
    io->write(io->context,crg+0x64,0x80);
    if(io->read(io->context,crg+0x68)&0x80){result=-23;goto restore;}
    r->stage=3;
    // No endpoint exists yet. Accept only actual PHY PCS power-ready, not
    // a successful write, lock of the parent FNPLL, or an all-ones read.
    for(unsigned us=0;us<=1000;us+=5) {
        r->pcs=io->read(io->context,phy+0x1400);r->ready_us=us;
        if(r->pcs==~0u){result=-20;goto restore;}
        if(r->pcs&0x80){r->ready=1;break;}
        io->delay_us(io->context,5);
    }
    r->pipe=io->read(io->context,phy+0x2400);
    r->pll=io->read(io->context,phy+0xb70);
    if(!r->ready)result=-24;
    else if(r->pipe==~0u || r->pll==~0u)result=-20;
    else {
        r->stage=4;
        if(after_ready) {
            result=after_ready(io,context);
            if(result==BKY_PCIE_RETAINED){r->retained=1;return result;}
            if(result==-25)return result; // preserve failed child/NoC clocks
        }
    }
restore:
    // Stop the controller before undoing the PHY table. Never stop its
    // clocks if a reset assertion failed; expose the restoration failure.
    if(resets) {
        io->write(io->context,crg+0x60,r->reset_before&reset_mask);
        if((io->read(io->context,crg+0x68)&reset_mask)!=(r->reset_before&reset_mask))return -25;
    }
    while(j.count) {
        --j.count;io->write(io->context,j.address[j.count],j.value[j.count]);
        if(io->read(io->context,j.address[j.count])!=j.value[j.count])r->mismatches++;
    }
    if(aux)io->write(io->context,sys+0x174,aux_mask&~r->aux_before);
    if(clocks)io->write(io->context,crg+0x14,clock_mask&~r->gate_before);
    r->gate_after=io->read(io->context,crg+0x18);
    r->reset_after=io->read(io->context,crg+0x68);
    r->aux_after=io->read(io->context,sys+0x178);
    r->restored=!r->mismatches && r->gate_after==r->gate_before &&
        r->reset_after==r->reset_before && r->aux_after==r->aux_before;
    return r->restored?result:-25;
#undef KSET
}
static int bky_pcie_kphy_session(const struct bky_pcie_apb_io *io,void *context)
{
    return bky_pcie_kphy_run(io,context,0,0);
}
#endif
