/* SPDX-License-Identifier: GPL-2.0-only
 * Bounded native station start + passive1/6/11 scan. No association or probes.
 * Original MP13 binary independently confirms536-byte request/callback528.
 */
#ifndef BKY_PCIE_HI1105_PASSIVE_SCAN_H
#define BKY_PCIE_HI1105_PASSIVE_SCAN_H
#include "pcie-hi1105-wifi-config.h"
#include "pcie-hi1105-rx-refill.h"
#include "hi1105-scan.h"
static void bky_wifi_passive_packet(volatile unsigned char *p)
{
    struct bky_wifi_scan_request request={0};
    request.bss_type=1;request.bssid_count=1;request.max_visits=1;
    for(unsigned n=0;n<6;n++)request.bssids[0][n]=0xff;
    for(unsigned n=0;n<3;n++) {
        unsigned channel=1+n*5;request.channels[n].number=(unsigned char)channel;
        request.channels[n].index=(unsigned char)(channel-1);
    }
    request.channel_count=3;request.dwell_ms=120;request.function=8;request.vap=1;
    bky_wifi_config_packet(p,6,61,sizeof(request),1);p[61]=7;
    const unsigned char *source=(const unsigned char *)&request;
    for(unsigned n=0;n<sizeof(request);n++)p[64+n]=source[n];
}
static void bky_wifi_start_packet(volatile unsigned char *p)
{
    bky_wifi_config_packet(p,2,60,28,1);
    p[64]=101;p[65]=0;p[66]=24;p[67]=0;
    /* Native recovery start ABI: management rate, HE,2.4GHz,20MHz,
     * ordinary station, channel1. Host ifindex/netdev remain zero. */
    p[68]=1;p[69]=10;p[73]=1;
}
static void bky_wifi_start_band_packet(volatile unsigned char *p,unsigned band)
{
    bky_wifi_start_packet(p);
    /* Original hmac_config_start_vap_event_15 with a CN-table channel36
     * station: only band and channel differ from the channel1 constructor.
     * This initializes the ordinary5GHz receive path before passive scans;
     * it does not enable probes, widen channels or alter country policy. */
    if(band==1){p[70]=1;p[73]=36;}
}
static void bky_wifi_full_passive_packet(volatile unsigned char *p)
{
    /* Use every valid channel in the original board's initialized CN table.
     * Keep the original536-byte passive ABI, one120ms visit/channel.
     * Cold-init's independent1/6/11 reference remains unchanged. */
    bky_wifi_passive_packet(p);
    for(unsigned n=0;n<BKY_WIFI_CHANNEL_COUNT;n++) {
        p[64+328+4*n]=bky_wifi_channels[n].number;
        p[64+329+4*n]=bky_wifi_channels[n].band;p[64+330+4*n]=0;
        p[64+331+4*n]=bky_wifi_channels[n].index;
    }
    p[64+500]=(unsigned char)BKY_WIFI_CHANNEL_COUNT;
}
static void bky_wifi_band_passive_packet(volatile unsigned char *p,unsigned band)
{
    bky_wifi_passive_packet(p);
    for(unsigned n=0;n<43*4;n++)p[64+328+n]=0;
    unsigned count=0;
    for(unsigned n=0;n<BKY_WIFI_CHANNEL_COUNT;n++)if(bky_wifi_channels[n].band==band) {
        p[64+328+4*count]=bky_wifi_channels[n].number;
        p[64+329+4*count]=(unsigned char)band;
        p[64+331+4*count]=bky_wifi_channels[n].index;count++;
    }
    p[64+500]=(unsigned char)count;
}
static void bky_wifi_active_5g_packet(volatile unsigned char *p)
{
    bky_wifi_band_passive_packet(p,1);
    /* Ordinary wildcard probe on the native CN non-DFS channels only.
     * DFS channels retain their separate passive visit. No country override
     * or change to transmit power/firmware regulatory decisions. */
    unsigned count=0;
    for(unsigned n=0;n<BKY_WIFI_CHANNEL_COUNT;n++) {
        const struct bky_wifi_channel *c=&bky_wifi_channels[n];
        if(c->band!=1 || (c->number>=52 && c->number<=144))continue;
        p[64+328+4*count]=c->number;p[64+329+4*count]=1;
        p[64+330+4*count]=0;p[64+331+4*count]=c->index;count++;
    }
    for(unsigned n=count*4;n<43*4;n++)p[64+328+n]=0;
    p[64+9]=1;p[64+11]=1;p[64+320]=1; /* ACTIVE, one wildcard SSID/probe. */
    p[64+500]=(unsigned char)count;p[64+502]=40;p[64+503]=0;
}
static int bky_wifi_passive_probe(const struct bky_hcc_io *io,unsigned char *pool,
                                    const struct bky_wifi_config_result *previous,
                                    struct bky_wifi_config_result *r)
{
    unsigned shared,host,table,tx,rd,wr,size,rc,ep;
    struct bky_hcc_result send={0};int result;
    *r=(struct bky_wifi_config_result){0};
    if(!previous || !previous->wlan_ready || !previous->version_received ||
       !previous->guard_ok || !previous->bme_restored)return -130;
    rc=io->reg.read(io->reg.context,0xf8000004)&0xffff;
    ep=io->reg.read(io->reg.context,0xf8400004)&0xffff;
    if((rc&7)!=2 || (ep&7)!=2 || !bky_wifi_translate(0x400072e4,4,&shared))return -130;
    if(!bky_wifi_translate(io->reg.read(io->reg.context,shared),4,&host) ||
       !bky_wifi_translate(io->reg.read(io->reg.context,host),352,&table))return -130;
    if(bky_hcc_ring(io,table,1,16,4,&tx,&rd,&wr,&size) || rd!=wr || wr!=previous->tx_wr)return -130;
    *r=*previous;r->stage=9;send.tx_wr=wr;
    bky_wifi_start_packet(pool+0x8000);
    for(unsigned round=0;round<3;round++) {
        volatile unsigned char *p=pool+0x9000+round*4096;
        bky_wifi_passive_packet(p);p[1]=(unsigned char)(61+round);
    }
    r->scan_prepared=3;
    io->sync(io->reg.context,pool+0x8000,0x3000+600);
    io->reg.write(io->reg.context,0xf8000004,rc|4);
    io->reg.write(io->reg.context,0xf8400004,ep|4);
    if((io->reg.read(io->reg.context,0xf8000004)&7)!=6 ||
       (io->reg.read(io->reg.context,0xf8400004)&7)!=6){result=-132;goto stop;}
    result=bky_wifi_config_send(io,table,tx,size,0x80008000,28,&send,&r->completion);if(result)goto stop;
    io->reg.delay_us(io->reg.context,50000);
    r->stage=10;r->scan_requested=1;
    for(unsigned round=0;round<3;round++) {
        r->scan_complete=0;r->scan_status=~0u;r->scan_rounds++;
        result=bky_wifi_config_send(io,table,tx,size,0x80009000+round*4096,536,&send,&r->completion);
        if(result)goto stop;
        for(unsigned ms=0;ms<2000;ms++) {
            r->wait_ms=ms;
            r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
            r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
            if(r->gerror || r->event_prod){result=-125;goto stop;}
            result=bky_edma_service(io,&r->completion);if(result)goto stop;
            bky_wifi_config_scan(io,pool,r);
            result=bky_wifi_rx_refill(io,pool,table,r);if(result)goto stop;
            if(r->scan_complete)break;
            io->reg.delay_us(io->reg.context,1000);
        }
        if(!r->scan_complete || r->scan_status){result=-138;goto stop;}
        r->scan_successes++;
        /* Drain remaining native completions before the next ordinary scan. */
        for(unsigned ms=0;ms<20;ms++) {
            result=bky_edma_service(io,&r->completion);if(result)goto stop;
            bky_wifi_config_scan(io,pool,r);
            result=bky_wifi_rx_refill(io,pool,table,r);if(result)goto stop;
            io->reg.delay_us(io->reg.context,1000);
        }
    }
    result=0;
stop:
    io->reg.write(io->reg.context,0xf8400004,ep);io->reg.write(io->reg.context,0xf8000004,rc);
    r->bme_restored=(io->reg.read(io->reg.context,0xf8400004)&0xffff)==ep &&
                   (io->reg.read(io->reg.context,0xf8000004)&0xffff)==rc;
    if(!r->bme_restored)return -124;
    io->reg.delay_us(io->reg.context,10000);
    r->tx_rd=io->reg.read(io->reg.context,table+40);r->tx_wr=send.tx_wr;
    r->rx_rd=io->reg.read(io->reg.context,table+8);
    io->sync(io->reg.context,pool,0x100000);r->guard_ok=bky_wifi_config_guard(pool,r);
    if(!r->guard_ok)return -126;
    return result;
}
#endif
