/* SPDX-License-Identifier: GPL-2.0-only
 * Documented WiFiCx association result, packed TLV fields (no C padding).
 */
#ifndef BKY_WIFICX_LINK_TLV_H
#define BKY_WIFICX_LINK_TLV_H
#include "wificx-bss-tlv.h"
#include "hi1105-link.h"
/* Internal unavailable value; the public LinkInfo contract specifies UINT32
 * fields but does not define an unknown-MCS encoding. Do not describe this
 * placeholder as a measured MCS or a documented WDI sentinel. */
#define BKY_WIFI_MCS_UNAVAILABLE (~0u)
static unsigned bky_wifi_link_quality(int rssi)
{
    if(rssi<=-100)return 0;
    if(rssi>=-50)return 100;
    return (unsigned)(2*(rssi+100));
}
static unsigned bky_wifi_link_state_tlv(unsigned char *out,unsigned capacity,
    const unsigned char local[6],const unsigned char peer[6],unsigned channel,
    unsigned tx_kbps,unsigned rx_kbps,int rssi,unsigned width_mhz,
    unsigned tx_mcs,unsigned rx_mcs)
{
    if(capacity<63 || !local || !peer || !bky_wifi_channel(channel) || rssi < -127 || rssi>0 ||
       (width_mhz!=20 && width_mhz!=40 && width_mhz!=80) ||
       (tx_mcs>0xff && tx_mcs!=BKY_WIFI_MCS_UNAVAILABLE) ||
       (rx_mcs>0xff && rx_mcs!=BKY_WIFI_MCS_UNAVAILABLE))return 0;
    bky_tlv_u16(out,0x56);bky_tlv_u16(out+2,15);
    for(unsigned n=0;n<6;n++)out[4+n]=peer[n];
    bky_tlv_u32(out+10,tx_kbps);bky_tlv_u32(out+14,rx_kbps);
    out[18]=(unsigned char)bky_wifi_link_quality(rssi);
    /* WDI 2.0.5 LinkInfo: link id, local/peer MAC, channel, band, RSSI,
     * bandwidth, Tx MCS and Rx MCS. Unavailable fields retain the internal
     * placeholder pending verification of the Windows consumer. */
    unsigned at=19;bky_tlv_u16(out+at,0x204);bky_tlv_u16(out+at+2,40);at+=4;
    bky_tlv_u32(out+at,0);at+=4;
    for(unsigned n=0;n<6;n++)out[at++]=local[n];
    for(unsigned n=0;n<6;n++)out[at++]=peer[n];
    bky_tlv_u32(out+at,channel);at+=4;
    bky_tlv_u32(out+at,channel<=14?1:2);at+=4;
    bky_tlv_u32(out+at,(unsigned)rssi);at+=4;
    bky_tlv_u32(out+at,width_mhz);at+=4;
    bky_tlv_u32(out+at,tx_mcs);at+=4;bky_tlv_u32(out+at,rx_mcs);at+=4;
    return at==63?at:0;
}
static unsigned bky_wifi_assoc_result_tlv(unsigned char *out,unsigned capacity,
    const struct bky_wifi_link *link,unsigned status,unsigned band,unsigned phy,
    const struct bky_wifi_bss *bss)
{
    unsigned auth_bytes=status && !link->req_bytes?link->auth_bytes:0;
    unsigned beacon_bytes=!status && bss?12+bss->ie_bytes:0;
    unsigned total=4+10+52+8;
    if(link->req_bytes)total+=4+link->req_bytes;
    if(link->resp_bytes)total+=4+link->resp_bytes;
    if(auth_bytes)total+=4+auth_bytes;
    if(beacon_bytes)total+=4+beacon_bytes;
    if(capacity<total || link->req_bytes>256 || link->resp_bytes>1536 || link->auth_bytes>6)return 0;
    if(bss && bss->ie_bytes>BKY_WIFI_BSS_IE_MAX)return 0;
    for(unsigned n=0;n<total;n++)out[n]=0;
    bky_tlv_u16(out,0x35);bky_tlv_u16(out+2,total-4);
    bky_tlv_u16(out+4,2);bky_tlv_u16(out+6,6);
    for(unsigned n=0;n<6;n++)out[8+n]=link->peer[n];
    bky_tlv_u16(out+14,0x2d);bky_tlv_u16(out+16,48);
    unsigned char *p=out+18;bky_tlv_u32(p,status);
    unsigned ieee=link->assoc_reply?link->assoc_status:link->auth_bytes?link->auth_status:0;
    bky_tlv_u32(p+4,ieee); /* No invented peer status for a timeout. */
    bky_tlv_u32(p+9,link->profile.auth);
    bky_tlv_u32(p+13,link->profile.cipher);bky_tlv_u32(p+17,link->profile.cipher);
    p[25]=1;p[26]=(unsigned char)(!status && link->authorized); /* DS support / port authorization */
    bky_tlv_u32(p+28,3); /* WDI_DS_UNKNOWN: no previous association. */
    bky_tlv_u32(p+36,band);
    unsigned at=66;
    /* Active definition is0x19. The obsolete0x69 alias is inside
     * #if WDI_DISABLED in the WDK, not part of this parser contract. */
    bky_tlv_u16(out+at,0x19);bky_tlv_u16(out+at+2,4);bky_tlv_u32(out+at+4,phy);at+=8;
    const unsigned char *frames[]={link->request,link->response,link->auth_response};
    unsigned sizes[]={link->req_bytes,link->resp_bytes,auth_bytes},tags[]={0x2e,0x2f,0x124};
    for(unsigned k=0;k<3;k++)if(sizes[k]) {
        bky_tlv_u16(out+at,tags[k]);bky_tlv_u16(out+at+2,sizes[k]);at+=4;
        for(unsigned n=0;n<sizes[k];n++)out[at++]=frames[k][n];
    }
    if(beacon_bytes) {
        bky_tlv_u16(out+at,0x30);bky_tlv_u16(out+at+2,beacon_bytes);at+=4;
        for(unsigned n=0;n<8;n++)out[at+n]=(unsigned char)(bss->timestamp>>(8*n));
        bky_tlv_u16(out+at+8,bss->interval);bky_tlv_u16(out+at+10,bss->capability);at+=12;
        for(unsigned n=0;n<bss->ie_bytes;n++)out[at++]=bss->ies[n];
    }
    return at==total?total:0;
}
#endif
