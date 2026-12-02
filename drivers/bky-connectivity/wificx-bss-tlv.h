/* SPDX-License-Identifier: GPL-2.0-only
 * WiFiCx documented BSS TLVs from real native beacon records. No fake peers.
 */
#ifndef BKY_WIFICX_BSS_TLV_H
#define BKY_WIFICX_BSS_TLV_H
#include "hi1105-bss.h"
static void bky_tlv_u16(unsigned char *p,unsigned value)
{p[0]=(unsigned char)value;p[1]=(unsigned char)(value>>8);}
static void bky_tlv_u32(unsigned char *p,unsigned value)
{for(unsigned n=0;n<4;n++)p[n]=(unsigned char)(value>>(8*n));}
static unsigned bky_wifi_bss_tlv(const struct bky_wifi_bss *bss,unsigned char *out,unsigned capacity)
{
    /* WDI_TLV_BEACON_FRAME/PROBE_RESPONSE_FRAME carry the management
     * BODY: timestamp8,interval2,capability2,then IEs. WifiCx's original
     * ReceiveBeaconOrProbe and Dot11GetIEBlobFromBeaconOrProbe skip12,
     * not the separate24-byte MAC header (BSSID has its own TLV). */
    unsigned total=54+bss->ie_bytes;
    if(bss->ie_bytes>BKY_WIFI_BSS_IE_MAX || capacity<total)return 0;
    bky_tlv_u16(out,8);bky_tlv_u16(out+2,total-4);
    bky_tlv_u16(out+4,2);bky_tlv_u16(out+6,6);
    for(unsigned n=0;n<6;n++)out[8+n]=bss->bssid[n];
    bky_tlv_u16(out+14,bss->subtype==0x50?9:10);bky_tlv_u16(out+16,12+bss->ie_bytes);
    for(unsigned n=0;n<8;n++)out[18+n]=(unsigned char)(bss->timestamp>>(8*n));
    bky_tlv_u16(out+26,bss->interval);bky_tlv_u16(out+28,bss->capability);
    for(unsigned n=0;n<bss->ie_bytes;n++)out[30+n]=bss->ies[n];
    unsigned at=30+bss->ie_bytes;
    bky_tlv_u16(out+at,11);bky_tlv_u16(out+at+2,8);
    bky_tlv_u32(out+at+4,(unsigned)bss->rssi);
    unsigned quality=bss->rssi<=-100?0:bss->rssi>=-50?100:(unsigned)(2*(bss->rssi+100));
    bky_tlv_u32(out+at+8,quality);at+=12;
    bky_tlv_u16(out+at,0x3a);bky_tlv_u16(out+at+2,8);
    bky_tlv_u32(out+at+4,bss->channel);bky_tlv_u32(out+at+8,bss->channel<=14?1:2);
    return total;
}
#endif
