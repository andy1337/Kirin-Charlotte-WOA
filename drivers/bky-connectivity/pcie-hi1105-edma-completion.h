/* SPDX-License-Identifier: GPL-2.0-only
 * Bounded polling equivalent of the native MP13 EDMA completion ISR.
 * Completion records retire entries from the original posted RX queue.
 * Reserved pages stay pinned; only a separate host consumer may repost them.
 * Register ABI also verified in the original engineering kernel binary:
 * oal_pcie_transfer_done_mp and oal_pcie_h2d_transfer_done.
 */
#ifndef BKY_PCIE_HI1105_EDMA_COMPLETION_H
#define BKY_PCIE_HI1105_EDMA_COMPLETION_H
struct bky_edma_completion {
    unsigned calls,acks,irq,status,first_irq,first_status;
    unsigned rx_pairs,tx_pairs,rx_packets,tx_packets,partial;
    unsigned count[4],low[4],high[4],invalid;
    unsigned tx_mask,cold_published,rx_count;
    unsigned rx_head,rx_tail,rx_reposted,budget_yields;
    unsigned char rx_queue[BKY_HCC_RX_COUNT],rx_owner[BKY_HCC_RX_COUNT];
    unsigned tx_head[2],tx_tail[2];
    unsigned char tx_queue[2][128],tx_pending[256];
};
static void bky_edma_rx_init(struct bky_edma_completion *r,unsigned count)
{
    r->rx_count=count;r->rx_head=0;r->rx_tail=count;
    for(unsigned n=0;n<count;n++){r->rx_queue[n]=(unsigned char)n;r->rx_owner[n]=1;}
    /* Normal HCC loop ring has three previously published packets. High
     * priority native MAC/config ring is initially empty. */
    r->tx_tail[0]=3;
    for(unsigned n=0;n<3;n++){r->tx_queue[0][n]=(unsigned char)n;r->tx_pending[n]=1;}
}
static int bky_edma_tx_publish_ring(struct bky_edma_completion *r,unsigned page,unsigned queue)
{
    if(queue>1 || page>=256 || r->tx_pending[page] || r->tx_tail[queue]-r->tx_head[queue]>=128)return -136;
    r->tx_queue[queue][r->tx_tail[queue]++%128]=(unsigned char)page;r->tx_pending[page]=1;
    return 0;
}
static int bky_edma_tx_publish(struct bky_edma_completion *r,unsigned page)
{return bky_edma_tx_publish_ring(r,page,1);}
static int bky_edma_pop(const struct bky_hcc_io *io,unsigned ctrl,unsigned direction,
                          struct bky_edma_completion *r)
{
    /* Native hardware reports paired channels, including zero-count entries.
     * Read count then address-low then address-high, exactly once per channel.
     * The native driver explicitly ignores stale addresses when count is0. */
    for(unsigned channel=0;channel<2;channel++) {
        unsigned index=direction*2+channel,at=ctrl+0x800+direction*24+channel*12;
        unsigned count=io->reg.read(io->reg.context,at);
        unsigned low=io->reg.read(io->reg.context,at+4);
        unsigned high=io->reg.read(io->reg.context,at+8);
        r->count[index]=count;r->low[index]=low;r->high[index]=high;
        if(!count)continue;
        unsigned page=(low-0x80000000u)>>12,valid=0;
        if(!direction)
            valid=low>=0x80010000u && page-16<r->rx_count;
        else
            valid=(page<16 && (r->tx_mask&(1u<<page))) ||
                  (page>=0x90 && page-0x90<r->cold_published);
        /* Each packet uses two hardware descriptors; no address is
         * dereferenced or newly mapped from a completion record. */
        if((count&1) || count>256 || high || (low&4095) || !valid) {
            r->invalid++;return -136;
        }
        if(direction) {
            unsigned packets=count>>1,queue=2;
            for(unsigned q=0;q<2;q++)if(r->tx_head[q]!=r->tx_tail[q] &&
               r->tx_queue[q][r->tx_head[q]%128]==page)queue=q;
            if(queue==2 || packets>r->tx_tail[queue]-r->tx_head[queue]) {
                r->invalid++;return -136;
            }
            for(unsigned n=0;n<packets;n++) {
                unsigned index=r->tx_queue[queue][r->tx_head[queue]++%128];
                if(!r->tx_pending[index]){r->invalid++;return -136;}
                r->tx_pending[index]=0;
            }
        } else {
            unsigned packets=count>>1;
            /* Exactly the native queue order, channel0 then channel1.
             * An in-range address alone does not grant buffer ownership. */
            if(packets>r->rx_tail-r->rx_head ||
               low!=0x80010000u+4096u*r->rx_queue[r->rx_head%BKY_HCC_RX_COUNT]) {
                r->invalid++;return -136;
            }
            for(unsigned n=0;n<packets;n++) {
                unsigned index=r->rx_queue[(r->rx_head+n)%BKY_HCC_RX_COUNT];
                if(index>=r->rx_count || r->rx_owner[index]!=1){r->invalid++;return -136;}
            }
            for(unsigned n=0;n<packets;n++) {
                unsigned index=r->rx_queue[r->rx_head++%BKY_HCC_RX_COUNT];
                r->rx_owner[index]=2; /* completion-owned, not yet reposted */
            }
        }
        if(direction)r->tx_packets+=count>>1;else r->rx_packets+=count>>1;
    }
    if(direction)r->tx_pairs++;else r->rx_pairs++;
    return 0;
}
static int bky_edma_service(const struct bky_hcc_io *io,struct bky_edma_completion *r)
{
    unsigned ctrl;
    if(!bky_wifi_translate(0x40007000,0x830,&ctrl))return -136;
    r->irq=io->reg.read(io->reg.context,ctrl+0x2ec);
    if(!r->calls)r->first_irq=r->irq;
    r->calls++;
    if(r->irq==~0u)return -136;
    unsigned ack=r->irq&0xc;
    if(ack) {
        io->reg.write(io->reg.context,ctrl+0x2f0,ack);r->acks++;
        /* Original g_pcie_ringbuf_bugfix_enable path flushes the clear. */
        (void)io->reg.read(io->reg.context,ctrl+0x2e0);
    }
    for(unsigned pass=0;pass<32;pass++) {
        unsigned status=io->reg.read(io->reg.context,ctrl+0x478);
        r->status=status;if(r->calls==1 && !pass)r->first_status=status;
        if(status==~0u)return -136;
        int result;
        /* Native pair-empty masks: RX bits1/3, TX bits5/7. */
        if(!(status&0xa)) {
            result=bky_edma_pop(io,ctrl,0,r);if(result)return result;
        }
        if(!(status&0xa0)) {
            result=bky_edma_pop(io,ctrl,1,r);if(result)return result;
        }
        if((status&0xa) && (status&0xa0)) {
            if((status&0xa)!=0xa || (status&0xa0)!=0xa0)r->partial++;
            return 0;
        }
    }
    r->budget_yields++;
    return 0; /* Ordinary bounded work: the next polling turn drains more. */
}
#endif
