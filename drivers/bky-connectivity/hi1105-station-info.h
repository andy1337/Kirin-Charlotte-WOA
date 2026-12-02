/* SPDX-License-Identifier: GPL-2.0-only
 * MP13/MP15 cfg483 station-info response. Counters are native observations,
 * never synthesized from HCC DMA completion. Serialized by the caller.
 */
#ifndef BKY_HI1105_STATION_INFO_H
#define BKY_HI1105_STATION_INFO_H
#include "hi1105-bss.h"
struct bky_wifi_station_info {
    unsigned pending,valid,revision,rssi_valid,rate_valid;
    int rssi,noise,snr[2];
    unsigned tx_kbps,rx_kbps,tx_mcs,tx_mcs_valid,tx_nss,width_mhz;
    unsigned rx_packets,tx_packets,rx_bytes,tx_bytes,tx_retries,rx_dropped,tx_failed;
    unsigned beacon_count,beacon_timeouts,channel_load,uplink_delay;
};
static unsigned bky_wifi_station_info_tx_kbps(const volatile unsigned char *p)
{
    unsigned flags=p[48],mcs=p[49],legacy=bky_bss_le16(p+50);
    if(flags&0x80)return 0; /* HE decoding awaits its board-specific contract. */
    if(flags&2)return legacy*100; /* VHT already in100kbps. */
    if(!(flags&1))return legacy*1000; /* Legacy field is inMbps. */
    if(mcs>15 || (flags&0x28))return 0; /* HT up to two streams,20/40MHz. */
    static const unsigned rates20[]={6500000,13000000,19500000,26000000,39000000,52000000,58500000,65000000};
    static const unsigned rates40[]={13500000,27000000,40500000,54000000,81000000,108000000,121500000,135000000};
    unsigned rate=(flags&4?rates40:rates20)[mcs%8]*(1+mcs/8);
    /* Exact cfg80211 integer ordering and rounding, return100kbps units. */
    if(flags&64)rate=(rate/9)*10;
    return ((rate+50000)/100000)*100;
}
static int bky_wifi_station_info_observe(struct bky_wifi_station_info *info,
    const volatile unsigned char *p,unsigned bytes)
{
    if(!info->pending || bytes!=60 || p[0]!=1)return 0;
    struct bky_wifi_station_info next={0};
    next.revision=info->revision+1;next.valid=1;
    next.rssi=(int)(signed char)p[1];next.rssi_valid=next.rssi>=-127 && next.rssi<-1;
    next.noise=(int)(short)bky_bss_le16(p+32);
    next.uplink_delay=bky_bss_le16(p+2);next.channel_load=bky_bss_le16(p+34);
    next.rx_packets=bky_bss_le32(p+4);next.tx_packets=bky_bss_le32(p+8);
    next.rx_bytes=bky_bss_le32(p+12);next.tx_bytes=bky_bss_le32(p+16);
    next.tx_retries=bky_bss_le32(p+20);next.rx_dropped=bky_bss_le32(p+24);next.tx_failed=bky_bss_le32(p+28);
    next.snr[0]=(int)(signed char)p[38];next.snr[1]=(int)(signed char)p[39];
    next.beacon_count=bky_bss_le32(p+40);next.beacon_timeouts=bky_bss_le32(p+44);
    next.tx_kbps=bky_wifi_station_info_tx_kbps(p);next.rx_kbps=bky_bss_le16(p+56)*100;
    next.tx_mcs=p[49];next.tx_nss=p[52];
    next.tx_mcs_valid=!(p[48]&0x80) && ((p[48]&2)?p[49]<=8:(p[48]&1) && p[49]<=15);
    next.width_mhz=p[48]&32?160:p[48]&8?80:p[48]&4?40:20;
    next.rate_valid=next.tx_kbps && next.rx_kbps;
    *info=next;return 1;
}
#endif
