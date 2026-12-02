/* SPDX-License-Identifier: GPL-2.0-only
 * Legacy OPEN/NONE station join configuration. Real selected BSS only.
 * Original MP13 serializer independently establishes72-byte FRW7/sub9 ABI.
 * This configures the selected channel/BSSID; it does not establish a link.
 */
#ifndef BKY_HI1105_JOIN_H
#define BKY_HI1105_JOIN_H
#include "pcie-hi1105-wifi-config.h"
static int bky_wifi_join_packet_phy(volatile unsigned char *p,unsigned sequence,
    const struct bky_wifi_bss *bss,const struct bky_wifi_phy *phy)
{
    if(!bss || !bss->ssid_bytes || bss->ssid_bytes>32 ||
       !bky_wifi_channel(bss->channel) || !bss->interval || !(bss->capability&1))return -141;
    unsigned flags=0,min_b=4,min_g=8;
    static const unsigned char rate_b[]={2,4,11,22},rate_g[]={12,18,24,36,48,72,96,108};
    for(unsigned at=0;at+2<=bss->ie_bytes;) {
        unsigned id=bss->ies[at],bytes=bss->ies[at+1];
        if(bytes>bss->ie_bytes-at-2)return -141;
        if(id==1 || id==50)for(unsigned n=0;n<bytes;n++) {
            unsigned rate=bss->ies[at+2+n]&127;
            for(unsigned k=0;k<4;k++)if(rate==rate_b[k]){flags|=1;if(k<min_b)min_b=k;}
            for(unsigned k=0;k<8;k++)if(rate==rate_g[k]){flags|=2;if(k<min_g)min_g=k;}
        }
        at+=bytes+2;
    }
    if(!flags)return -141;
    bky_wifi_config_packet(p,9,sequence,72,1);p[61]=7;
    for(unsigned n=0;n<72;n++)p[64+n]=0;
    for(unsigned n=0;n<6;n++)p[64+n]=bss->bssid[n];
    p[70]=(unsigned char)bss->interval;p[71]=(unsigned char)(bss->interval>>8);
    const struct bky_wifi_channel *channel=bky_wifi_channel(bss->channel);
    p[72]=bss->channel;p[73]=channel->band;p[75]=channel->index;
    if(phy)p[74]=(unsigned char)phy->bandwidth;
    p[80]=1; /* Original non_frame_filter=true; beacon_filter=false. */
    for(unsigned n=0;n<bss->ssid_bytes;n++)p[84+n]=bss->ssid[n];
    p[120]=(unsigned char)flags;
    unsigned char ht[40];if(bky_wifi_ht20(bss,ht))p[120]|=4;
    if(phy && phy->protocol==6)p[120]|=8;
    p[121]=(unsigned char)(min_b<4?min_b:0);p[122]=(unsigned char)(min_g<8?min_g:0);
    return 0;
}
static int bky_wifi_join_packet(volatile unsigned char *p,unsigned sequence,const struct bky_wifi_bss *bss)
{return bky_wifi_join_packet_phy(p,sequence,bss,0);}
#endif
