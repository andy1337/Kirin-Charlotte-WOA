/* SPDX-License-Identifier: GPL-2.0-only
 * MP13 peer HT/VHT negotiation. Native handles: HT40B, VHT20B.
 * Wide channels are restricted to complete groups in this board's CN table.
 * This pure module performs no I/O and does not enable a driver capability.
 */
#ifndef BKY_HI1105_PHY_H
#define BKY_HI1105_PHY_H
#include "hi1105-ht.h"
struct bky_wifi_phy {
    unsigned protocol,width_mhz,bandwidth,nss;
    unsigned char ht[40],vht[20];
};
static void bky_wifi_phy_u16(unsigned char *p,unsigned value)
{p[0]=(unsigned char)value;p[1]=(unsigned char)(value>>8);}
static void bky_wifi_phy_u32(unsigned char *p,unsigned value)
{for(unsigned n=0;n<4;n++)p[n]=(unsigned char)(value>>(8*n));}
/* At most two local streams, MCS0..8. Reserved/unsupported NSS stay3. */
static unsigned bky_wifi_vht_mcs_intersection(unsigned map)
{
    unsigned result=0xfff0;
    for(unsigned n=0;n<2;n++) {
        unsigned mcs=(map>>(2*n))&3;
        result|=(mcs==3?3:mcs>1?1:mcs)<<(2*n);
    }
    return result;
}
static unsigned bky_wifi_phy_group(unsigned primary,unsigned center,unsigned width)
{
    unsigned count=width/20;
    if(primary<=14 || (width!=40 && width!=80))return 0;
    unsigned start=center-(count-1)*2;
    unsigned member=0;
    for(unsigned n=0;n<count;n++) {
        unsigned channel=start+4*n;
        const struct bky_wifi_channel *c=bky_wifi_channel(channel);
        if(!c || !c->band)return 0;
        if(channel==primary)member=1;
    }
    /* Native channel placements, not arbitrary adjacent table entries. */
    if(width==40 && center!=38 && center!=46 && center!=54 && center!=62 && center!=151 && center!=159)return 0;
    if(width==80 && center!=42 && center!=58 && center!=155)return 0;
    return member;
}
/* Return1 for a negotiated HT/VHT peer,0 for a legacy peer. The caller
 * chooses its legacy protocol separately. maximum_mhz is the local policy;
 * 2.4GHz stays20MHz until OBSS/coexistence handling is implemented. */
static unsigned bky_wifi_phy_ies(const unsigned char *ies,unsigned bytes,unsigned channel,
    unsigned require_wmm,unsigned maximum_mhz,struct bky_wifi_phy *phy)
{
    *phy=(struct bky_wifi_phy){0};phy->width_mhz=20;
    if(!bky_wifi_channel(channel) || !bky_wifi_ht20_ies(ies,bytes,require_wmm,phy->ht))return 0;
    const unsigned char *ht=0,*op=0,*vht=0,*vop=0;
    for(unsigned at=0;at<bytes;) {
        if(bytes-at<2 || ies[at+1]>bytes-at-2)return 0;
        unsigned id=ies[at],n=ies[at+1];const unsigned char *p=ies+at+2;
        if(id==45 && n==26)ht=p;
        if(id==61 && n==22)op=p;
        if(id==191 && n==12)vht=p;
        if(id==192 && n==5)vop=p;
        at+=n+2;
    }
    phy->protocol=5;phy->nss=phy->ht[7]?2:1;
    if(channel>14 && maximum_mhz>=40 && ht && (ht[0]&2) && op && op[0]==channel && (op[1]&4)) {
        unsigned secondary=op[1]&3;
        unsigned center=secondary==1?channel+2:secondary==3?channel-2:0;
        if(bky_wifi_phy_group(channel,center,40)) {
            phy->width_mhz=40;phy->bandwidth=secondary==1?1:2;
            phy->ht[4]|=(unsigned char)(2|(ht[0]&64));
            phy->ht[17]|=(unsigned char)(op[1]&7);
        }
    }
    if(channel<=14 || !vht || !vop)return 1;
    unsigned rx=bky_wifi_vht_mcs_intersection(bky_bss_le16(vht+4));
    unsigned tx=bky_wifi_vht_mcs_intersection(bky_bss_le16(vht+8));
    if((rx&3)==3 || (tx&3)==3)return 1;
    unsigned nss=((rx&12)!=12 && (tx&12)!=12 && phy->ht[7])?2:1;
    unsigned basic=bky_bss_le16(vop+3);
    for(unsigned n=0;n<8;n++) {
        unsigned required=(basic>>(2*n))&3;
        if(required!=3 && (n>=nss || required>((tx>>(2*n))&3) || required>((rx>>(2*n))&3)))return 1;
    }
    phy->protocol=6;
    if(phy->width_mhz==40 && maximum_mhz>=80 && vop[0]==1 && !vop[2] &&
       bky_wifi_phy_group(channel,vop[1],80)) {
        unsigned index=(channel-(vop[1]-6))/4;
        unsigned expected_secondary=(index&1)?3:1;
        if((op[1]&3)==expected_secondary) {
            static const unsigned char modes[]={3,5,4,6};
            phy->width_mhz=80;phy->bandwidth=modes[index];
        }
    }
    unsigned cap=bky_bss_le32(vht);
    /* Peer capability bits remain peer facts. SGI is intersected with the
     * local width, as the original parser intersects the local MIB. */
    cap&=~0x60u;if(phy->width_mhz==80)cap|=bky_bss_le32(vht)&0x20;
    static const unsigned mpdu[]={3895,7991,11454};
    bky_wifi_phy_u16(phy->vht,mpdu[(cap&3)<3?(cap&3):0]);
    bky_wifi_phy_u16(phy->vht+2,bky_bss_le16(vop+3));
    bky_wifi_phy_u32(phy->vht+4,cap);
    bky_wifi_phy_u16(phy->vht+8,tx);bky_wifi_phy_u16(phy->vht+10,rx);
    unsigned highest_rx=rx==bky_bss_le16(vht+4)?bky_bss_le16(vht+6)&0x1fff:0;
    unsigned highest_tx=tx==bky_bss_le16(vht+8)?bky_bss_le16(vht+10)&0x1fff:0;
    bky_wifi_phy_u32(phy->vht+12,highest_rx|(highest_tx<<13));
    phy->vht[16]=1;phy->vht[17]=vop[0];phy->vht[18]=vop[1];phy->vht[19]=vop[2];
    phy->nss=nss;
    return 1;
}
/* Association responses can omit operation IEs already received in beacons.
 * Use the response's capabilities, retain only the missing operation fields,
 * and never grow beyond the capability/width offered in our request. */
static unsigned bky_wifi_phy_association_offer(const struct bky_wifi_bss *bss,
    const unsigned char *response,unsigned bytes,const struct bky_wifi_phy *request,struct bky_wifi_phy *phy)
{
    struct bky_wifi_phy offered=*request;
    *phy=(struct bky_wifi_phy){0};phy->width_mhz=20;
    if(offered.protocol!=5 && offered.protocol!=6)return 0;
    const unsigned char *element[4]={0};unsigned lengths[4]={0};
    static const unsigned ids[]={45,61,191,192},sizes[]={26,22,12,5};
    for(unsigned pass=0;pass<2;pass++) {
        const unsigned char *p=pass?response:bss->ies;unsigned size=pass?bytes:bss->ie_bytes;
        for(unsigned at=0;at<size;) {
            if(size-at<2 || p[at+1]>size-at-2)return 0;
            for(unsigned n=0;n<4;n++)if(p[at]==ids[n] && p[at+1]==sizes[n] && (pass || (n&1))) {
                if(n>=2 && offered.protocol!=6)continue;
                element[n]=p+at;lengths[n]=sizes[n]+2;
            }
            at+=p[at+1]+2;
        }
    }
    unsigned char ies[73];unsigned at=0;
    for(unsigned n=0;n<4;n++)if(element[n]) {
        for(unsigned k=0;k<lengths[n];k++)ies[at++]=element[n][k];
    }
    if(!bky_wifi_phy_ies(ies,at,bss->channel,0,offered.width_mhz,phy))return 0;
    if(phy->nss>offered.nss)phy->nss=offered.nss;
    for(unsigned n=0;n<2;n++)phy->ht[6+n]&=offered.ht[6+n];
    phy->ht[4]=(unsigned char)((phy->ht[4]&~0x60u)|(phy->ht[4]&offered.ht[4]&0x60));
    if(phy->protocol==6) {
        phy->vht[4]=(unsigned char)((phy->vht[4]&~0x60u)|(phy->vht[4]&offered.vht[4]&0x60));
        for(unsigned direction=0;direction<2;direction++) {
            unsigned off=8+2*direction,map=bky_bss_le16(phy->vht+off),old=bky_bss_le16(offered.vht+off),intersection=0xffff;
            for(unsigned n=0;n<phy->nss;n++) {
                unsigned a=(map>>(2*n))&3,b=(old>>(2*n))&3;
                unsigned m=(a==3 || b==3)?3:a<b?a:b;
                intersection=(intersection&~(3u<<(2*n)))|(m<<(2*n));
            }
            if(intersection!=map) {
                bky_wifi_phy_u16(phy->vht+off,intersection);
                /* Highest-rate fields cannot describe a larger MCS set. */
                for(unsigned k=12;k<16;k++)phy->vht[k]=0;
            }
        }
    }
    return 1;
}
static unsigned bky_wifi_phy_association_maximum(const struct bky_wifi_bss *bss,
    const unsigned char *response,unsigned bytes,unsigned maximum_mhz,struct bky_wifi_phy *phy)
{
    struct bky_wifi_phy offered;
    if(!bky_wifi_phy_ies(bss->ies,bss->ie_bytes,bss->channel,1,maximum_mhz,&offered)) {
        *phy=(struct bky_wifi_phy){0};phy->width_mhz=20;return 0;
    }
    return bky_wifi_phy_association_offer(bss,response,bytes,&offered,phy);
}
static unsigned bky_wifi_phy_association(const struct bky_wifi_bss *bss,
    const unsigned char *response,unsigned bytes,struct bky_wifi_phy *phy)
{return bky_wifi_phy_association_maximum(bss,response,bytes,80,phy);}
/* Negotiated PHY ceiling, not measured throughput/current firmware rate.
 * direction_tx means host transmission (therefore the peer RX MCS map). */
static unsigned bky_wifi_phy_rate_kbps(const struct bky_wifi_phy *phy,unsigned direction_tx)
{
    static const unsigned ht20[]={6500,13000,19500,26000,39000,52000,58500,65000};
    static const unsigned ht40[]={13500,27000,40500,54000,81000,108000,121500,135000};
    static const unsigned vht20[]={6500,13000,19500,26000,39000,52000,58500,65000,78000};
    static const unsigned vht40[]={13500,27000,40500,54000,81000,108000,121500,135000,162000};
    static const unsigned vht80[]={29250,58500,87750,117000,175500,234000,263250,292500,351000};
    unsigned result=0,short_gi=phy->ht[4]&(phy->width_mhz==20?32:64);
    if(phy->protocol==6) {
        unsigned map=bky_bss_le16(phy->vht+(direction_tx?10:8));
        const unsigned *rates=phy->width_mhz==80?vht80:phy->width_mhz==40?vht40:vht20;
        if(phy->width_mhz==80)short_gi=phy->vht[4]&32;
        for(unsigned n=0;n<phy->nss;n++) {
            unsigned m=(map>>(2*n))&3;if(m==3)continue;
            unsigned value=rates[m?8:7]*(n+1);
            if(short_gi)value=((value*10+450)/900)*100;
            if(value>result)result=value;
        }
    } else if(phy->protocol==5) {
        const unsigned *rates=phy->width_mhz==40?ht40:ht20;
        for(unsigned n=0;n<phy->nss*8;n++)if(phy->ht[6+n/8]&(1u<<(n%8))) {
            unsigned value=rates[n%8]*(1+n/8);
            if(short_gi)value=((value*10+450)/900)*100;
            if(value>result)result=value;
        }
    }
    return result;
}
#endif
