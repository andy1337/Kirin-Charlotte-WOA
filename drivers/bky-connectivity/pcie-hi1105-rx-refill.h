/* SPDX-License-Identifier: GPL-2.0-only
 * Repost only native-completed AND host-consumed (or dropped) pinned RX pages.
 * No mapping, allocation, domain change or completion-derived pointer.
 */
#ifndef BKY_PCIE_HI1105_RX_REFILL_H
#define BKY_PCIE_HI1105_RX_REFILL_H
#include "pcie-hi1105-wifi-config.h"
static int bky_wifi_rx_refill(const struct bky_hcc_io *io,unsigned char *pool,
                               unsigned table,struct bky_wifi_config_result *r)
{
    unsigned base,rd,wr,size,doorbell;
    struct bky_edma_completion *done=&r->completion;
    if(!done->rx_count || done->rx_count>BKY_HCC_RX_COUNT ||
       done->rx_tail-done->rx_head>done->rx_count ||
       bky_hcc_ring(io,table,0,8,3,&base,&rd,&wr,&size) ||
       wr!=done->rx_tail*8u || !bky_wifi_translate(0x400072d4,4,&doorbell))return -139;
    unsigned count=0;
    for(unsigned n=0;n<done->rx_count && wr-rd<size;n++) {
        if(done->rx_owner[n]!=2 || !r->seen[n])continue;
        volatile unsigned char *p=pool+BKY_HCC_RX_START+n*4096;
        for(unsigned k=0;k<1624;k++)p[k]=0xa5;
        io->sync(io->reg.context,(void *)p,4096);
        unsigned at=base+(wr&(size-1));
        io->reg.write(io->reg.context,at,0x80010000u+4096u*n);
        io->reg.write(io->reg.context,at+4,0);
        done->rx_queue[done->rx_tail++%BKY_HCC_RX_COUNT]=(unsigned char)n;
        done->rx_owner[n]=1;done->rx_reposted++;
        r->seen[n]=0;r->headers[n]=0;wr+=8;count++;
    }
    if(count) {
        io->reg.write(io->reg.context,table+12,wr);
        if(io->reg.read(io->reg.context,table+12)!=wr)return -139;
        io->reg.write(io->reg.context,doorbell,0x40);
    }
    return 0;
}
#endif
