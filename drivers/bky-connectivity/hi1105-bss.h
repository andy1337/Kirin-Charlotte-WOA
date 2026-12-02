/* SPDX-License-Identifier: GPL-2.0-only
 * Native MP13 scanned-BSS decoding. Layout verified against hmac_hcc_adapt,
 * hmac_scan_bss and actual read-only v115 RX pages. No environment identities
 * are compiled into the driver; raw information elements remain byte-exact.
 */
#ifndef BKY_HI1105_BSS_H
#define BKY_HI1105_BSS_H
#include "hi1105-channel.h"
#define BKY_WIFI_BSS_MAX 64u
#define BKY_WIFI_BSS_IE_MAX 1530u
struct bky_wifi_bss {
    unsigned char bssid[6],ssid[32],ssid_bytes,channel,subtype,mac_header[24];
    unsigned char rx_channel;
    int rssi;
    unsigned short interval,capability,ie_bytes;
    unsigned long long timestamp;
    unsigned observations,rsn,wpa;
    unsigned char ies[BKY_WIFI_BSS_IE_MAX];
};
struct bky_wifi_bss_cache {
    unsigned count,reports,updates,ignored,full;
    struct bky_wifi_bss entry[BKY_WIFI_BSS_MAX];
};
static unsigned bky_bss_le16(const volatile unsigned char *p)
{return (unsigned)p[0]|((unsigned)p[1]<<8);}
static unsigned bky_bss_le32(const volatile unsigned char *p)
{return bky_bss_le16(p)|(bky_bss_le16(p+2)<<16);}
/* 0 means another native event, 1 means a decoded real scanned BSS. */
static int bky_wifi_bss_decode(const volatile unsigned char *p,unsigned bytes,
                              struct bky_wifi_bss *out)
{
    if(bytes<64 || p[0] || p[2]!=1 || ((p[3]>>2)&3) ||
       p[6]!=5 || p[7]!=3 || p[8]!=0x10)return 0;
    unsigned length=bky_bss_le16(p+3)>>4;
    if(length<30 || length>1560 || length>bytes-64 ||
       (p[12]&63)!=24 || bky_bss_le16(p+13)!=length+6 ||
       (p[28]!=0x80 && p[28]!=0x50))return 0;
    unsigned ie_bytes=length-30,ssid_at=0,ssid_bytes=0,has_ssid=0,rsn=0,wpa=0;
    unsigned ds_channel=0,ht_channel=0;
    for(unsigned at=0;at<ie_bytes;) {
        if(ie_bytes-at<2)return 0;
        unsigned type=p[76+at],size=p[77+at];
        if(size>ie_bytes-at-2)return 0;
        if(type==0 && !has_ssid) {
            if(size>32)return 0;
            has_ssid=1;ssid_at=78+at;ssid_bytes=size;
        }
        if(type==48)rsn=1;
        /* Native mac_ie_get_chan_num prefers DS, then HT operation, and
         * only then the receive channel. Adjacent-channel beacon reception
         * is normal; the receive channel is not necessarily the AP channel. */
        if(type==3 && size==1 && bky_wifi_channel(p[78+at]) && !ds_channel)
            ds_channel=p[78+at];
        if(type==61 && size>=1 && bky_wifi_channel(p[78+at]) && !ht_channel)
            ht_channel=p[78+at];
        if(type==221 && size>=4 && !p[78+at] && p[79+at]==0x50 &&
           p[80+at]==0xf2 && p[81+at]==1)wpa=1;
        at+=size+2;
    }
    unsigned channel=ds_channel?ds_channel:ht_channel?ht_channel:p[16];
    if(!has_ssid || !bky_wifi_channel(channel))return 0;
    *out=(struct bky_wifi_bss){0};
    for(unsigned n=0;n<6;n++)out->bssid[n]=p[44+n];
    for(unsigned n=0;n<24;n++)out->mac_header[n]=p[28+n];
    for(unsigned n=0;n<ssid_bytes;n++)out->ssid[n]=p[ssid_at+n];
    for(unsigned n=0;n<ie_bytes;n++)out->ies[n]=p[76+n];
    out->ssid_bytes=(unsigned char)ssid_bytes;out->channel=(unsigned char)channel;out->subtype=p[28];
    out->rx_channel=p[16];
    unsigned signal=bky_bss_le32(p+64+length-18);
    out->rssi=(signal&0x80000000u)?-(int)(~signal)-1:(int)signal;
    out->interval=(unsigned short)bky_bss_le16(p+72);
    out->capability=(unsigned short)bky_bss_le16(p+74);
    out->timestamp=(unsigned long long)bky_bss_le32(p+64)|((unsigned long long)bky_bss_le32(p+68)<<32);
    out->ie_bytes=(unsigned short)ie_bytes;out->rsn=rsn;out->wpa=wpa;out->observations=1;
    return 1;
}
static void bky_wifi_bss_observe(struct bky_wifi_bss_cache *cache,
                                const volatile unsigned char *p,unsigned bytes)
{
    struct bky_wifi_bss record;
    cache->reports++;
    if(!bky_wifi_bss_decode(p,bytes,&record)){cache->ignored++;return;}
    for(unsigned n=0;n<cache->count;n++) {
        unsigned same=1;
        for(unsigned k=0;k<6;k++)if(cache->entry[n].bssid[k]!=record.bssid[k])same=0;
        if(same) {
            record.observations=cache->entry[n].observations+1;
            unsigned hidden=1;
            for(unsigned k=0;k<record.ssid_bytes;k++)if(record.ssid[k])hidden=0;
            /* Hidden beacons follow a directed probe response during an
             * ordinary scan. Preserve its resolved name and original IEs;
             * update signal/timing without replacing it with an empty SSID.
             * A different channel is a fresh record, never a hidden merge. */
            if(hidden && cache->entry[n].ssid_bytes &&
               record.channel==cache->entry[n].channel && record.rsn==cache->entry[n].rsn &&
               record.wpa==cache->entry[n].wpa && record.capability==cache->entry[n].capability) {
                cache->entry[n].rssi=record.rssi;cache->entry[n].rx_channel=record.rx_channel;
                cache->entry[n].timestamp=record.timestamp;cache->entry[n].interval=record.interval;
                cache->entry[n].observations=record.observations;cache->updates++;return;
            }
            cache->entry[n]=record;cache->updates++;return;
        }
    }
    if(cache->count==BKY_WIFI_BSS_MAX){cache->full++;return;}
    cache->entry[cache->count++]=record;
}
#endif
