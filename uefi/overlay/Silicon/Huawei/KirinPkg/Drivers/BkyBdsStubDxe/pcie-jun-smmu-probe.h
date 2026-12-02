/* SPDX-License-Identifier: GPL-2.0-only
 * PCIe0 TCU snapshot, after native register assignment and live link clocks.
 * Native LP clock request only; no stream/table/translation or DMA change.
 */
#ifndef BKY_PCIE_JUN_SMMU_PROBE_H
#define BKY_PCIE_JUN_SMMU_PROBE_H
#include "pcie-jun-apb.h"
struct bky_smmu_probe_result {
    unsigned stage,lp_before,ack_before,lp_after,ack_after,clock_us,restored;
    unsigned idr0,idr1,idr5,cr0,cr0ack,cr1,cr2,gbpa,gerror;
    unsigned strtab[3],cmdq[4],tbu[2];
};
static int bky_smmu_probe(const struct bky_pcie_apb_io *io,struct bky_smmu_probe_result *r)
{
    const unsigned base=0xee200000;unsigned changed=0;int result=0;
    *r=(struct bky_smmu_probe_result){0};
    unsigned gate=io->read(io->context,0xee262018),reset=io->read(io->context,0xee262068);
    if(gate==~0u || reset==~0u || (gate&0xc00)!=0xc00 || (reset&0x28))return -80;
    r->stage=1;r->lp_before=io->read(io->context,base+0x30000);
    r->ack_before=io->read(io->context,base+0x30004);
    if(r->lp_before==~0u || r->ack_before==~0u)return -81;
    if(!(r->lp_before&1)){changed=1;io->write(io->context,base+0x30000,r->lp_before|1);}
    for(unsigned us=0;us<1000;us++) {
        unsigned ack=io->read(io->context,base+0x30004);r->clock_us=us;
        if(ack==~0u){result=-81;goto restore;}
        if(ack&0x10)goto clock_ready;
        io->delay_us(io->context,1);
    }
    result=-82;goto restore;
clock_ready:
    r->stage=2;
    r->idr0=io->read(io->context,base);r->idr1=io->read(io->context,base+4);
    r->idr5=io->read(io->context,base+0x14);
    r->cr0=io->read(io->context,base+0x20);r->cr0ack=io->read(io->context,base+0x24);
    r->cr1=io->read(io->context,base+0x28);r->cr2=io->read(io->context,base+0x2c);
    r->gbpa=io->read(io->context,base+0x44);r->gerror=io->read(io->context,base+0x60);
    r->strtab[0]=io->read(io->context,base+0x80);r->strtab[1]=io->read(io->context,base+0x84);
    r->strtab[2]=io->read(io->context,base+0x88);
    r->cmdq[0]=io->read(io->context,base+0x90);r->cmdq[1]=io->read(io->context,base+0x94);
    r->cmdq[2]=io->read(io->context,base+0x98);r->cmdq[3]=io->read(io->context,base+0x9c);
    r->tbu[0]=io->read(io->context,0xee080000);r->tbu[1]=io->read(io->context,0xee080004);
    if(r->cr0==~0u || r->cr0ack==~0u || r->tbu[0]==~0u || r->tbu[1]==~0u)result=-81;
    else r->stage=3;
restore:
    if(changed)io->write(io->context,base+0x30000,r->lp_before);
    for(unsigned us=0;us<1000;us++) {
        r->lp_after=io->read(io->context,base+0x30000);
        r->ack_after=io->read(io->context,base+0x30004);
        if(r->lp_after==r->lp_before && (r->ack_after&0x10)==(r->ack_before&0x10)) {
            r->restored=1;break;
        }
        io->delay_us(io->context,1);
    }
    return r->restored?result:-83;
}
#endif
