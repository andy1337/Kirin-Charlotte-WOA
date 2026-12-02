/* SPDX-License-Identifier: GPL-2.0-only
 * Ordinary station link state. No credentials/passwords are retained here.
 */
#ifndef BKY_HI1105_LINK_H
#define BKY_HI1105_LINK_H
#include "hi1105-bss.h"
#include "hi1105-phy.h"
enum bky_wifi_station_operation {
    BKY_WIFI_JOIN=1,BKY_WIFI_DTIM,BKY_WIFI_PEER,BKY_WIFI_AUTH,
    BKY_WIFI_RATES,BKY_WIFI_JOIN_STATE,BKY_WIFI_AUTH_STATE,BKY_WIFI_AUTH_DONE,
    BKY_WIFI_ASSOC_STATE,BKY_WIFI_ASSOC,BKY_WIFI_USER_AUTH,BKY_WIFI_USER_ASSOC,
    BKY_WIFI_USER_CAP,BKY_WIFI_USER_INFO,BKY_WIFI_USER_RATE,BKY_WIFI_VAP_INFO,
    BKY_WIFI_NSS,BKY_WIFI_UP,BKY_WIFI_IDLE,BKY_WIFI_DELETE,BKY_WIFI_PORT_INIT,
    BKY_WIFI_ADD_KEY,BKY_WIFI_DEL_KEY,BKY_WIFI_NOTIFY_ALG,
    BKY_WIFI_POWER_SAVE_OFF,BKY_WIFI_POWER_SAVE_ON,
    BKY_WIFI_POWER_MODE_OFF,BKY_WIFI_POWER_MODE_FAST,BKY_WIFI_QUERY_INFO,
    BKY_WIFI_CLEAR_CHANNEL_CAL,BKY_WIFI_SELECT_CHANNEL
};
struct bky_wifi_key {
    unsigned index,pairwise,sequence_bytes;
    unsigned char material[16],sequence[16];
};
struct bky_wifi_profile {unsigned auth,cipher;};
struct bky_wifi_link {
    struct bky_wifi_profile profile;
    unsigned assoc_waiting,assoc_reply,assoc_status,aid,associated,authorized;
    unsigned req_bytes,resp_bytes,auth_bytes,auth_status,stage,peer_present,disconnected,reason,key_mask,ht;
    unsigned group_key_mask;
    unsigned phy_active;
    struct bky_wifi_phy phy;
    unsigned char own[6],peer[6],auth_response[6],request[256],response[1536];
};
/* WPA2 group-key rotation overlaps old/new GTK slots. Removing one slot
 * must not close the controlled port while another installed GTK remains. */
static void bky_wifi_link_key_update(struct bky_wifi_link *link,const struct bky_wifi_key *key,unsigned remove)
{
    if(key->pairwise) {
        if(remove)link->key_mask&=~1u;else link->key_mask|=1;
    } else {
        if(remove)link->group_key_mask&=~(1u<<key->index);else link->group_key_mask|=1u<<key->index;
        if(link->group_key_mask)link->key_mask|=2;else link->key_mask&=~2u;
    }
    link->authorized=link->key_mask==3;
}
static unsigned bky_wifi_link_rate_kbps(const struct bky_wifi_link *link)
{
    if(link->phy_active) {
        unsigned rate=bky_wifi_phy_rate_kbps(&link->phy,1);if(rate)return rate;
    }
    unsigned char ht[40];
    if(!link->ht || link->resp_bytes<6 ||
       !bky_wifi_ht20_ies(link->response+6,link->resp_bytes-6,0,ht))return 54000;
    static const unsigned long_gi[]={6500,13000,19500,26000,39000,52000,58500,65000};
    static const unsigned short_gi[]={7200,14400,21700,28900,43300,57800,65000,72200};
    unsigned limit=0;
    for(unsigned n=0;n<16;n++)if(ht[6+n/8]&(1u<<(n%8))) {
        unsigned value=(ht[4]&32?short_gi:long_gi)[n%8]*(1+n/8);
        if(value>limit)limit=value;
    }
    return limit?limit:54000;
}
static unsigned bky_wifi_rates(const struct bky_wifi_bss *bss,unsigned char rates[12])
{
    static const unsigned char supported[]={2,4,11,22,12,18,24,36,48,72,96,108};
    unsigned used=0;
    for(unsigned at=0;at+2<=bss->ie_bytes;) {
        unsigned id=bss->ies[at],size=bss->ies[at+1];
        if(size>bss->ie_bytes-at-2)return 0;
        if(id==1 || id==50)for(unsigned n=0;n<size;n++) {
            unsigned rate=bss->ies[at+2+n],known=0,exists=0;
            for(unsigned k=bss->channel>14?4:0;k<12;k++)if((rate&127)==supported[k])known=1;
            for(unsigned k=0;k<used;k++)if((rates[k]&127)==(rate&127))exists=1;
            if(!known && (rate&128))return 0; /* Cannot satisfy this basic rate. */
            if(known && !exists && used<12)rates[used++]=(unsigned char)rate;
        }
        at+=size+2;
    }
    return used;
}
static unsigned bky_wifi_legacy_protocol(const struct bky_wifi_bss *bss)
{
    if(bss->channel>14)return 0; /* 11a, OFDM. */
    unsigned char rates[12];unsigned count=bky_wifi_rates(bss,rates);
    for(unsigned n=0;n<count;n++)if((rates[n]&127)>=24)return 3; /* mixed 11bg */
    return 1; /* 11b */
}
static unsigned bky_wifi_protocol(const struct bky_wifi_bss *bss)
{unsigned char ht[40];return bky_wifi_ht20(bss,ht)?5:bky_wifi_legacy_protocol(bss);}
static int bky_wifi_rsn_psk_ccmp(const struct bky_wifi_bss *bss)
{
    for(unsigned at=0;at+2<=bss->ie_bytes;) {
        unsigned size=bss->ies[at+1];if(size>bss->ie_bytes-at-2)return 0;
        if(bss->ies[at]==48) {
            const unsigned char *p=bss->ies+at+2;unsigned pos=8,pair=0,psk=0;
            if(size<18 || bky_bss_le16(p)!=1 || p[2] || p[3]!=15 || p[4]!=172 || p[5]!=4)return 0;
            unsigned count=bky_bss_le16(p+6);if(!count || count>(size-pos)/4)return 0;
            for(unsigned n=0;n<count;n++,pos+=4)
                if(!p[pos] && p[pos+1]==15 && p[pos+2]==172 && p[pos+3]==4)pair=1;
            if(size-pos<2)return 0;count=bky_bss_le16(p+pos);pos+=2;
            if(!count || count>(size-pos)/4)return 0;
            for(unsigned n=0;n<count;n++,pos+=4)
                if(!p[pos] && p[pos+1]==15 && p[pos+2]==172 && p[pos+3]==2)psk=1;
            if(size-pos==1 || (size-pos>=2 && (bky_bss_le16(p+pos)&64)))return 0;
            return pair && psk;
        }
        at+=size+2;
    }
    return 0;
}
static int bky_wifi_profile_matches(const struct bky_wifi_bss *bss,const struct bky_wifi_profile *p)
{
    if(p->auth==1 && !p->cipher)return !bss->rsn && !bss->wpa && !(bss->capability&16);
    return p->auth==7 && p->cipher==4 && (bss->capability&16) && bky_wifi_rsn_psk_ccmp(bss);
}
static unsigned bky_wifi_assoc_body_phy(unsigned char body[256],const struct bky_wifi_bss *bss,
    const struct bky_wifi_profile *profile,const struct bky_wifi_phy *phy)
{
    unsigned char rates[12];unsigned count=bky_wifi_rates(bss,rates);
    if(!count || !bky_wifi_profile_matches(bss,profile))return 0;
    /* ESS plus the selected privacy mode. HT20 is offered only to an HT/WMM
     * AP; two-stream MCS, no U-APSD or A-MSDU/40MHz capability. */
    body[0]=(unsigned char)(1u|(profile->cipher?16u:0u));body[1]=0;
    body[2]=10;body[3]=0;unsigned at=4;
    body[at++]=0;body[at++]=bss->ssid_bytes;
    for(unsigned n=0;n<bss->ssid_bytes;n++)body[at++]=bss->ssid[n];
    body[at++]=1;body[at++]=(unsigned char)(count>8?8:count);
    for(unsigned n=0;n<count && n<8;n++)body[at++]=rates[n];
    if(count>8){body[at++]=50;body[at++]=(unsigned char)(count-8);for(unsigned n=8;n<count;n++)body[at++]=rates[n];}
    if(profile->cipher) {
        static const unsigned char rsn[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
        for(unsigned n=0;n<sizeof(rsn);n++)body[at++]=rsn[n];
    }
    unsigned char ht[40];
    unsigned use_ht=bky_wifi_ht20(bss,ht);
    if(phy) {
        use_ht=phy->protocol==5 || phy->protocol==6;
        for(unsigned n=0;n<40;n++)ht[n]=phy->ht[n];
    }
    if(use_ht) {
        static const unsigned char wmm[]={221,7,0,0x50,0xf2,2,0,1,0};
        for(unsigned n=0;n<sizeof(wmm);n++)body[at++]=wmm[n];
        body[at++]=45;body[at++]=26;
        unsigned begin=at;for(unsigned n=0;n<26;n++)body[at++]=0;
        body[begin]=(unsigned char)(0x0c|(phy?ht[4]&0x62:0x20));
        body[begin+3]=ht[6];body[begin+4]=ht[7];
        body[begin+15]=1; /* TX MCS set defined, same as RX. */
        if(phy && phy->protocol==6) {
            body[at++]=191;body[at++]=12;begin=at;
            for(unsigned n=0;n<12;n++)body[at++]=0;
            body[begin]=(unsigned char)(phy->width_mhz==80?phy->vht[4]&32:0);
            /* RX/TX intersection is directional: peer TX limits local RX. */
            for(unsigned n=0;n<2;n++) {
                body[begin+4+n]=phy->vht[8+n];
                body[begin+8+n]=phy->vht[10+n];
            }
        }
    }
    return at;
}
static unsigned bky_wifi_assoc_body(unsigned char body[256],const struct bky_wifi_bss *bss,
                                     const struct bky_wifi_profile *profile)
{return bky_wifi_assoc_body_phy(body,bss,profile,0);}
#endif
