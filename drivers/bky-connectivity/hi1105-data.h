/* SPDX-License-Identifier: GPL-2.0-only
 * Bounded legacy station Ethernet/LLC translation. Firmware owns CCMP;
 * only real completed native RX packets enter this host FIFO.
 */
#ifndef BKY_HI1105_DATA_H
#define BKY_HI1105_DATA_H
#include "hi1105-link.h"
#define BKY_WIFI_ETH_MAX 1514u
#define BKY_WIFI_WLAN_MAX 1550u
#define BKY_WIFI_RX_SLOTS 128u
#define BKY_WIFI_TX_BATCH 32u
struct bky_wifi_tx_frame {unsigned bytes;unsigned char payload[BKY_WIFI_ETH_MAX];};
struct bky_wifi_ethernet {
    unsigned bytes,header_bytes;
    unsigned char payload[BKY_WIFI_ETH_MAX],header[26],llc[8];
};
/* WiFiCx queues carry Native802.11, while native HMAC's normal data
 * constructor starts with Ethernet. Translate only a complete normal MSDU;
 * keep the real firmware MAC/LLC header alongside received Ethernet data. */
static unsigned bky_wifi_tx_80211(unsigned char out[BKY_WIFI_ETH_MAX],
    const unsigned char *frame,unsigned bytes,const unsigned char own[6],const unsigned char peer[6])
{
    if(bytes<32 || bytes>BKY_WIFI_WLAN_MAX || (frame[0]&0x7f)!=8 || (frame[1]&7)!=1 || (frame[22]&15))return 0;
    unsigned header=(frame[0]&128)?26:24;
    if(bytes<header+8)return 0;
    if(header==26 && (frame[24]&128))return 0; /* No A-MSDU negotiation. */
    for(unsigned n=0;n<6;n++)if(frame[4+n]!=peer[n] || frame[10+n]!=own[n])return 0;
    const unsigned char *llc=frame+header;
    if(llc[0]!=0xaa || llc[1]!=0xaa || llc[2]!=3 || llc[3] || llc[4] || (llc[5] && llc[5]!=0xf8))return 0;
    unsigned length=bytes-header-8+14;if(length>BKY_WIFI_ETH_MAX)return 0;
    for(unsigned n=0;n<6;n++){out[n]=frame[16+n];out[6+n]=frame[10+n];}
    out[12]=llc[6];out[13]=llc[7];
    for(unsigned n=header+8;n<bytes;n++)out[14+n-header-8]=frame[n];
    return length;
}
static unsigned bky_wifi_rx_80211(unsigned char *out,unsigned capacity,const struct bky_wifi_ethernet *source)
{
    unsigned header=source->header_bytes;
    if((header!=24 && header!=26) || source->bytes<14 || source->bytes>BKY_WIFI_ETH_MAX)return 0;
    unsigned total=header+8+source->bytes-14;if(total>capacity)return 0;
    for(unsigned n=0;n<header;n++)out[n]=source->header[n];
    for(unsigned n=0;n<8;n++)out[header+n]=source->llc[n];
    for(unsigned n=14;n<source->bytes;n++)out[header+8+n-14]=source->payload[n];
    return total;
}
struct bky_wifi_data {
    unsigned head,tail,received,dropped,transmitted;
    struct bky_wifi_ethernet rx[BKY_WIFI_RX_SLOTS];
};
static int bky_wifi_data_packet(volatile unsigned char *p,unsigned sequence,
    const struct bky_wifi_link *link,const unsigned char *ethernet,unsigned bytes)
{
    if(!link->associated || bytes<14 || bytes>BKY_WIFI_ETH_MAX)return -144;
    unsigned eapol=ethernet[12]==0x88 && ethernet[13]==0x8e;
    if(!eapol && !link->authorized)return -144;
    for(unsigned n=0;n<6;n++)if(ethernet[6+n]!=link->own[n])return -144;
    unsigned body=bytes-6;
    for(unsigned n=0;n<64+((body+3u)&~3u);n++)p[n]=0;
    p[0]=0;p[1]=(unsigned char)sequence;p[2]=1;p[3]=(unsigned char)(body<<4);p[4]=(unsigned char)(body>>4);
    p[6]=2;p[8]=0x10; /* Native HOST_DRX=2; WLAN_DTX=8 is forwarding. */
    /* Native CB19: HOST_DRX, DATA, one MPDU/netbuf, 24B first-MSDU
     * header, non-QoS voice queue (TID6/AC3), peer1/serviceVAP1. */
    p[9]=2;p[10]=2;p[12]=0x81;p[13]=(unsigned char)body;p[14]=(unsigned char)(body>>8);
    p[15]=0x98;p[16]=0x36;p[18]=1;p[19]=1;
    p[11]=31; /* Native MAC_DATA_BUTT/ordinary data classifier result. */
    if(eapol){p[11]=1;p[16]=0x37;p[19]|=64;if(bytes>=21 && ethernet[15]==3 && (ethernet[20]&8))p[20]|=8;}
    p[28]=8;p[29]=1; /* DATA/ToDS. Firmware applies actual installed key. */
    if(link->ht && !eapol) {
        /* Native QoS Data, 26-byte MAC header, TID0/AC_BE. Header is kept
         * in the fixed MAC slot; LLC/payload remain at the native offset64. */
        p[28]=0x88;p[15]=0x9a;p[16]=0;
    }
    if(link->profile.cipher && !eapol)p[29]|=64;
    for(unsigned n=0;n<6;n++){p[32+n]=link->peer[n];p[38+n]=link->own[n];p[44+n]=ethernet[n];}
    p[64]=0xaa;p[65]=0xaa;p[66]=3;
    p[70]=ethernet[12];p[71]=ethernet[13];
    for(unsigned n=14;n<bytes;n++)p[72+n-14]=ethernet[n];
    return (int)body;
}
static int bky_wifi_data_decode(struct bky_wifi_ethernet *out,const struct bky_wifi_link *link,
    const volatile unsigned char *p,unsigned bytes)
{
    if(!link->associated || bytes<72 || p[0] || p[2]!=1 || p[6]!=6 || p[7] || p[8]!=16)return 0;
    unsigned pad=(p[3]>>2)&3,body=bky_bss_le16(p+3)>>4,header=p[12]&63,frame=bky_bss_le16(p+13);
    if(body<8 || body>bytes-64-pad || (header!=24 && header!=26) ||
       frame<header+8 || frame-header>body || (p[28]&0x0c)!=8 || (p[29]&7)!=2 || (p[50]&15))return 0;
    for(unsigned n=0;n<6;n++)if(p[38+n]!=link->peer[n])return 0;
    if(!(p[32]&1))for(unsigned n=0;n<6;n++)if(p[32+n]!=link->own[n])return 0;
    const volatile unsigned char *llc=p+64+pad;unsigned length=frame-header;
    if(llc[0]!=0xaa || llc[1]!=0xaa || llc[2]!=3 || llc[3] || llc[4] || (llc[5] && llc[5]!=0xf8))return 0;
    unsigned eapol=llc[6]==0x88 && llc[7]==0x8e;
    if(!eapol && !link->authorized)return 0;
    if(length+6>BKY_WIFI_ETH_MAX)return 0;
    out->bytes=length+6;
    out->header_bytes=header;
    for(unsigned n=0;n<header;n++)out->header[n]=p[28+n];
    for(unsigned n=0;n<8;n++)out->llc[n]=llc[n];
    for(unsigned n=0;n<6;n++){out->payload[n]=p[32+n];out->payload[6+n]=p[44+n];}
    for(unsigned n=6;n<length;n++)out->payload[6+n]=llc[n];
    return 1;
}
static int bky_wifi_data_rx(struct bky_wifi_data *data,const struct bky_wifi_link *link,
    const volatile unsigned char *p,unsigned bytes)
{
    if(data->tail-data->head==BKY_WIFI_RX_SLOTS){data->dropped++;return 0;}
    if(!bky_wifi_data_decode(&data->rx[data->tail%BKY_WIFI_RX_SLOTS],link,p,bytes))return 0;
    data->tail++;data->received++;return 1;
}
#endif
