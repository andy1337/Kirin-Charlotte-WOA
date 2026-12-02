/* SPDX-License-Identifier: GPL-2.0-only
 * Serialized PASSIVE_LEVEL native data service. Uses only reserved page14;
 * completion owns reuse, RX addresses and SMMU domain remain unchanged.
 */
#ifndef BKY_PCIE_HI1105_DATA_SERVICE_H
#define BKY_PCIE_HI1105_DATA_SERVICE_H
#include "pcie-hi1105-wifi-request.h"
/* Normal associated-radio lifetime. The native MP13 driver enables mastering
 * for operation and clears it for suspend. Keep exactly the inherited bounded
 * DMA domain and pinned buffers; disconnect/fault/D0Exit restore the off state. */
static int bky_wifi_dma_stop(const struct bky_hcc_io *io,struct bky_wifi_config_result *r)
{
    if(!r->dma_running)return 0;
    io->reg.write(io->reg.context,0xf8400004,r->run_ep_command);
    io->reg.write(io->reg.context,0xf8000004,r->run_rc_command);
    r->bme_restored=(io->reg.read(io->reg.context,0xf8400004)&0xffff)==r->run_ep_command &&
        (io->reg.read(io->reg.context,0xf8000004)&0xffff)==r->run_rc_command;
    if(!r->bme_restored)return -124;
    r->dma_running=0;return 0;
}
static int bky_wifi_dma_start(const struct bky_hcc_io *io,struct bky_wifi_config_result *r)
{
    if(r->dma_running || !r->link.associated || !r->guard_ok || !r->bme_restored ||
       !r->wlan_ready || !r->completion.rx_count ||
       io->reg.read(io->reg.context,0xee200024)!=13 ||
       (io->reg.read(io->reg.context,0xee080004)&3)!=3 ||
       io->reg.read(io->reg.context,0xee264610)!=0x1000e00 ||
       io->reg.read(io->reg.context,0xee264614)!=0x1000e00 ||
       (io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064)) ||
       io->reg.read(io->reg.context,0xee2100a8))return -130;
    unsigned rc=io->reg.read(io->reg.context,0xf8000004)&0xffff;
    unsigned ep=io->reg.read(io->reg.context,0xf8400004)&0xffff;
    if((rc&7)!=2 || (ep&7)!=2)return -130;
    r->run_rc_command=rc;r->run_ep_command=ep;r->dma_running=1;
    io->reg.write(io->reg.context,0xf8000004,rc|4);
    io->reg.write(io->reg.context,0xf8400004,ep|4);
    if((io->reg.read(io->reg.context,0xf8000004)&0xffff)!=(rc|4) ||
       (io->reg.read(io->reg.context,0xf8400004)&0xffff)!=(ep|4)) {
        int stopped=bky_wifi_dma_stop(io,r);return stopped?stopped:-132;
    }
    return 0;
}
static void bky_wifi_data_wait(const struct bky_hcc_io *io,unsigned poll)
{
    /* DMA normally completes before a scheduler tick. A bounded160us initial
     * poll avoids sleeping an entire tick for that completion. Fall back to
     * the existing1ms delay; the total wait stays bounded near200ms. */
    io->reg.delay_us(io->reg.context,poll<16?10u:1000u);
}
static int bky_wifi_ba_service(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,unsigned table)
{
    for(unsigned tid=0;tid<8;tid++) {
        struct bky_wifi_ba_tid *t=&r->ba.tid[tid];
        if(!t->pending)continue;
        unsigned base,rd,wr,size;
        if(bky_hcc_ring(io,table,1,16,4,&base,&rd,&wr,&size) || rd!=wr || wr!=r->tx_wr)return -130;
        for(unsigned poll=0;poll<216 && r->completion.tx_pending[13];poll++) {
            int result=bky_edma_service(io,&r->completion);if(result)return result;
            bky_wifi_config_scan(io,pool,r);
            result=bky_wifi_rx_refill(io,pool,table,r);if(result)return result;
            if(r->completion.tx_pending[13])bky_wifi_data_wait(io,poll);
        }
        if(r->completion.tx_pending[13])return -140;
        unsigned pending=t->pending,generation=t->generation;
        unsigned bytes=bky_wifi_ba_packet(pool+0xd000,r->next_sequence++,&r->link,tid,t);
        if(!bytes)continue;
        r->join_prepared=1;
        io->sync(io->reg.context,pool+0xd000,64+((bytes+3u)&~3u));
        struct bky_hcc_result send={0};send.tx_wr=wr;
        int result=bky_wifi_config_send(io,table,base,size,0x8000d000,bytes,&send,&r->completion);
        r->tx_wr=send.tx_wr;if(result)return result;
        for(unsigned poll=0;poll<216;poll++) {
            result=bky_edma_service(io,&r->completion);if(result)return result;
            bky_wifi_config_scan(io,pool,r);
            result=bky_wifi_rx_refill(io,pool,table,r);if(result)return result;
            if(!r->completion.tx_pending[13])break;
            bky_wifi_data_wait(io,poll);
        }
        if(r->completion.tx_pending[13])return -138;
        if(pending==1)r->ba.responses++;else r->ba.syncs++;
        if(t->generation==generation)t->pending=0;
    }
    return 0;
}
static int bky_wifi_data_service_core(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,const unsigned char *ethernet,unsigned bytes,unsigned check_guard)
{
    unsigned long long begin=io->counter?io->counter(io->reg.context):0;
    unsigned shared,host,table,tx=0,rd=0,wr=0,size=0;
    unsigned rc=io->reg.read(io->reg.context,0xf8000004)&0xffff;
    unsigned ep=io->reg.read(io->reg.context,0xf8400004)&0xffff;
    r->data_device_ticks=r->data_guard_ticks=0;
    if(!r->guard_ok || !r->bme_restored || !r->link.associated ||
       (rc&7)!=(r->dma_running?6u:2u) || (ep&7)!=(r->dma_running?6u:2u) || !bky_wifi_translate(0x400072e4,4,&shared) ||
       !bky_wifi_translate(io->reg.read(io->reg.context,shared),4,&host) ||
       !bky_wifi_translate(io->reg.read(io->reg.context,host),352,&table))return -130;
    if(ethernet && bky_hcc_ring(io,table,2,16,4,&tx,&rd,&wr,&size))return -130;
    struct bky_hcc_result send={0};send.tx_wr=wr;int result=0;
    io->reg.write(io->reg.context,0xf8000004,rc|4);io->reg.write(io->reg.context,0xf8400004,ep|4);
    if((io->reg.read(io->reg.context,0xf8000004)&7)!=6 ||
       (io->reg.read(io->reg.context,0xf8400004)&7)!=6){result=-132;goto stop;}
    /* Wait for a previous late completion before modifying its DMA page. */
    for(unsigned poll=0;poll<216;poll++) {
        result=bky_edma_service(io,&r->completion);if(result)goto stop;
        bky_wifi_config_scan(io,pool,r);
        result=bky_wifi_rx_refill(io,pool,table,r);if(result)goto stop;
        if(!ethernet || !r->completion.tx_pending[14])break;
        bky_wifi_data_wait(io,poll);
    }
    if(ethernet) {
        if(r->completion.tx_pending[14]){result=-140;goto stop;}
        volatile unsigned char *p=pool+0xe000;
        int length=bky_wifi_data_packet(p,r->next_sequence,&r->link,ethernet,bytes);
        if(length<0){result=length;goto stop;}
        r->next_sequence++;r->data_prepared=1;io->sync(io->reg.context,(void *)p,64+((length+3u)&~3u));
        result=bky_wifi_send_ring(io,table,tx,size,0x8000e000,(unsigned)length,&send,&r->completion,2);
        if(result)goto stop;
        for(unsigned poll=0;poll<216;poll++) {
            result=bky_edma_service(io,&r->completion);if(result)goto stop;
            bky_wifi_config_scan(io,pool,r);
            result=bky_wifi_rx_refill(io,pool,table,r);if(result)goto stop;
            if(!r->completion.tx_pending[14]){r->data.transmitted++;break;}
            bky_wifi_data_wait(io,poll);
        }
        if(r->completion.tx_pending[14]){result=-138;goto stop;}
    }
    /* TX DMA completion precedes RF transmission and the AP's reply. Normal
     * RUNNING mode keeps mastering enabled between work items; only the
     * bounded diagnostic mode needs a20ms receive window before restoring
     * the off state. Both paths retain completion-owned pinned buffers. */
    for(unsigned ms=0;ms<(r->dma_running?1u:20u);ms++) {
        result=bky_edma_service(io,&r->completion);if(result)goto stop;
        bky_wifi_config_scan(io,pool,r);
        result=bky_wifi_rx_refill(io,pool,table,r);if(result)goto stop;
        if(!r->dma_running)io->reg.delay_us(io->reg.context,1000);
    }
    result=bky_wifi_ba_service(io,pool,r,table);if(result)goto stop;
    bky_wifi_ba_expire(&r->ba,&r->data);
stop:
    r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
    r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
    io->reg.write(io->reg.context,0xf8400004,ep);io->reg.write(io->reg.context,0xf8000004,rc);
    r->bme_restored=(io->reg.read(io->reg.context,0xf8400004)&0xffff)==ep &&
        (io->reg.read(io->reg.context,0xf8000004)&0xffff)==rc;
    if(!r->bme_restored)return -124;
    unsigned long long guard_start=io->counter?io->counter(io->reg.context):0;
    if(check_guard) {
        io->sync(io->reg.context,pool,0x100000);r->guard_ok=bky_wifi_config_guard(pool,r);
    }
    if(io->counter) {
        unsigned long long end=io->counter(io->reg.context);
        r->data_device_ticks=guard_start-begin;r->data_guard_ticks=end-guard_start;
    }
    if(!r->guard_ok)return -126;
    if(r->gerror || r->event_prod)return -125;
    return result;
}
static int bky_wifi_data_service(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,const unsigned char *ethernet,unsigned bytes)
{return bky_wifi_data_service_core(io,pool,r,ethernet,bytes,1);}
static int bky_wifi_data_batch(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,const struct bky_wifi_tx_frame *tx,unsigned count,
    struct bky_wifi_ethernet *rx,unsigned capacity,unsigned *received)
{
    *received=0;
    if(count>BKY_WIFI_TX_BATCH || (count && !tx) || (capacity && !rx))return -144;
    unsigned long long device_ticks=0;int result=0;
    unsigned packets_before=r->packets,rx_before=r->completion.rx_head;
    unsigned tx_before=r->completion.tx_packets;
    if(count)r->guard_dirty[0]|=1u<<14;
    r->guard_dirty[0]|=1u<<13; /* Ordinary BA/control page, including late completions. */
    /* All frames are private host copies. Reuse the same pinned TX page only
     * after each real completion. Drain RX into private staging between TXs;
     * publish neither RX nor OS TX completion until the full final guard. */
    for(unsigned n=0;n<(count?count:1u);n++) {
        result=bky_wifi_data_service_core(io,pool,r,count?tx[n].payload:NULL,count?tx[n].bytes:0,0);
        device_ticks+=r->data_device_ticks;
        if(result)break;
        while(r->data.head!=r->data.tail && *received<capacity)
            rx[(*received)++]=r->data.rx[r->data.head++%BKY_WIFI_RX_SLOTS];
    }
    unsigned long long start=io->counter?io->counter(io->reg.context):0;
    /* Check every completed RX page and the TX/control pages touched by this
     * batch before publishing private copies to Windows. Also walk eight
     * additional pool pages on each active batch and retain a complete250ms
     * sweep. Descriptor bounds/ownership, SMMU domain and allowed prefixes
     * are unchanged. Without a clock, retain the full conservative check. */
    unsigned long long now=r->ba.now_ms;
    unsigned activity=count || *received || r->packets!=packets_before ||
        r->completion.rx_head!=rx_before || r->completion.tx_packets!=tx_before;
    if(result || !now || !r->idle_guard_ms || now<r->idle_guard_ms || now-r->idle_guard_ms>=250) {
        io->sync(io->reg.context,pool,0x100000);r->guard_ok=bky_wifi_config_guard(pool,r);
        r->idle_guard_ms=now;
        for(unsigned n=0;n<8;n++)r->guard_dirty[n]=0;
    } else if(activity) {
        for(unsigned n=0;n<8;n++) {
            unsigned page=r->guard_cursor++&255;
            r->guard_dirty[page>>5]|=1u<<(page&31);
        }
        io->sync(io->reg.context,pool,0x100000);
        r->guard_ok=bky_wifi_config_guard_pages(pool,r,r->guard_dirty);
        for(unsigned n=0;n<8;n++)r->guard_dirty[n]=0;
    }
    r->data_device_ticks=device_ticks;
    r->data_guard_ticks=io->counter?io->counter(io->reg.context)-start:0;
    if(!r->guard_ok)result=-126;
    if(result)*received=0;
    return result;
}
#endif
