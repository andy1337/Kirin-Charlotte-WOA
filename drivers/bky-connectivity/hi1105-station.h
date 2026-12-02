/* SPDX-License-Identifier: GPL-2.0-only
 * Native legacy OPEN/NONE station control for the selected host candidate.
 * No protected-profile downgrade and no association result fabrication.
 */
#ifndef BKY_HI1105_STATION_H
#define BKY_HI1105_STATION_H
#include "hi1105-join.h"
static void bky_wifi_station_cfg(volatile unsigned char *p,unsigned seq,unsigned cfg,unsigned bytes)
{
    bky_wifi_config_packet(p,2,seq,bytes+4,1);
    for(unsigned n=64;n<64+((bytes+7u)&~3u);n++)p[n]=0;
    p[64]=(unsigned char)cfg;p[65]=(unsigned char)(cfg>>8);
    p[66]=(unsigned char)bytes;p[67]=(unsigned char)(bytes>>8);
}
/* Native hmac_chan_do_sync: FRW7/sub15,40-byte ordinary channel record.
 * CSA/OBSS state is deliberately not synthesized by this association helper.
 * Callers must complete the board's calibration/channel lifecycle separately. */
static int bky_wifi_select_channel_packet(volatile unsigned char *p,unsigned sequence,
    const struct bky_wifi_bss *bss,const struct bky_wifi_phy *phy)
{
    const struct bky_wifi_channel *channel=bky_wifi_channel(bss->channel);
    if(!channel || !phy || (phy->width_mhz!=20 && phy->width_mhz!=40 && phy->width_mhz!=80))return -141;
    if((phy->width_mhz==20 && phy->bandwidth) || (phy->width_mhz==40 && (phy->bandwidth<1 || phy->bandwidth>2)) ||
       (phy->width_mhz==80 && (phy->bandwidth<3 || phy->bandwidth>6)))return -141;
    if(phy->width_mhz>20) {
        static const int center_delta[]={0,2,-2,6,-2,2,-6};
        unsigned center=(unsigned)((int)bss->channel+center_delta[phy->bandwidth]);
        if(!bky_wifi_phy_group(bss->channel,center,phy->width_mhz))return -141;
    }
    bky_wifi_config_packet(p,15,sequence,40,1);p[61]=7;
    for(unsigned n=64;n<104;n++)p[n]=0;
    p[64]=channel->number;p[65]=channel->band;p[66]=(unsigned char)phy->bandwidth;p[67]=channel->index;
    p[100]=1; /* en_switch_immediately */
    return 40;
}
static int bky_wifi_station_packet(volatile unsigned char *p,unsigned sequence,
                                    const struct bky_wifi_bss *bss,
                                    const unsigned char own[6],unsigned operation)
{
    /* Reuse the same bounded OPEN/legacy/rate validation for every stage. */
    unsigned char validated[136];
    if(bky_wifi_join_packet(validated,sequence,bss))return -141;
    if(operation==BKY_WIFI_JOIN) {
        for(unsigned n=0;n<136;n++)p[n]=validated[n];return 72;
    }
    if(operation==BKY_WIFI_DTIM) {
        unsigned count=0,period=0;
        for(unsigned at=0;at+2<=bss->ie_bytes;) {
            unsigned size=bss->ies[at+1];
            if(size>bss->ie_bytes-at-2)return -141;
            if(bss->ies[at]==5 && size>=4){count=bss->ies[at+2];period=bss->ies[at+3];break;}
            at+=size+2;
        }
        if(!period || count>=period)return -141;
        bky_wifi_config_packet(p,10,sequence,16,1);p[61]=7;
        p[64]=(unsigned char)count;p[68]=(unsigned char)period;
        for(unsigned n=0;n<6;n++)p[72+n]=bss->bssid[n];
        p[78]=1;return 16;
    }
    if(operation==BKY_WIFI_PEER) {
        /* One station peer: native host resource index1, first free RA LUT0.
         * The service VAP's group-user index0 is a separate resource. */
        if(bss->rssi < -128 || bss->rssi>0)return -141;
        bky_wifi_config_packet(p,1,sequence,80,1);p[61]=7;
        for(unsigned n=128;n<144;n++)p[n]=0;
        p[64]=1;
        for(unsigned n=0;n<6;n++)p[66+n]=bss->bssid[n];
        p[142]=(unsigned char)bss->rssi;return 80;
    }
    if(operation==BKY_WIFI_AUTH) {
        if(!own || (own[0]&1))return -141;
        unsigned any=0;for(unsigned n=0;n<6;n++)any|=own[n];if(!any)return -141;
        bky_hcc_packet(p,0,sequence,6);p[0]=0;p[2]=1;
        p[6]=7;p[7]=0;p[8]=0x10;p[13]=30;p[18]=1;
        p[28]=0xb0;
        for(unsigned n=0;n<6;n++) {
            p[32+n]=bss->bssid[n];p[38+n]=own[n];p[44+n]=bss->bssid[n];
        }
        /* Match the original overlapping MAC-header move's reserved bytes. */
        for(unsigned n=0;n<4;n++)p[52+n]=own[2+n];
        for(unsigned n=0;n<6;n++)p[56+n]=bss->bssid[n];
        p[66]=1; /* OPEN algorithm0, transaction1, status0. */
        return 6;
    }
    return -141;
}
/* Typed native station operations. Bounds are fixed by this adapter's
 * single legacy20MHz station; no arbitrary configuration-command interface. */
static int bky_wifi_station_link_packet_phy(volatile unsigned char p[512],unsigned sequence,
    const struct bky_wifi_bss *bss,const unsigned char own[6],unsigned operation,
    const struct bky_wifi_link *link,const struct bky_wifi_key *key,const struct bky_wifi_phy *phy)
{
    if(phy && operation==BKY_WIFI_JOIN) {
        int result=bky_wifi_join_packet_phy(p,sequence,bss,phy);return result?result:72;
    }
    if(operation<=BKY_WIFI_AUTH)return bky_wifi_station_packet(p,sequence,bss,own,operation);
    if(operation==BKY_WIFI_QUERY_INFO) {
        if(!link || !link->associated)return -141;
        bky_wifi_station_cfg(p,sequence,483,7);p[68]=1;
        for(unsigned n=0;n<6;n++)p[69+n]=link->peer[n];
        return 11;
    }
    if(operation==BKY_WIFI_SELECT_CHANNEL) {
        if(!link || !link->associated)return -141;
        return bky_wifi_select_channel_packet(p,sequence,bss,phy);
    }
    unsigned char valid[136],rates[12];
    if(bky_wifi_join_packet(valid,sequence,bss))return -141;
    if(operation==BKY_WIFI_CLEAR_CHANNEL_CAL) {
        /* Original MP15 uses only this clear request. Its native
         * update_cur_chn_cali_data callback is NULL, unlike MP16. */
        bky_wifi_station_cfg(p,sequence,4038,0);return 4;
    }
    if(operation==BKY_WIFI_POWER_MODE_OFF || operation==BKY_WIFI_POWER_MODE_FAST) {
        if(!link || !link->associated)return -141;
        /* hmac_config_set_sta_pm_on sends mode494 before switch232.
         * Board INI ps_mode=1 is MIN_FAST_PS; NO_POWERSAVE is0. */
        bky_wifi_station_cfg(p,sequence,494,1);
        p[68]=(unsigned char)(operation==BKY_WIFI_POWER_MODE_FAST);
        return 5;
    }
    if(operation==BKY_WIFI_POWER_SAVE_OFF || operation==BKY_WIFI_POWER_SAVE_ON) {
        if(!link || !link->associated)return -141;
        /* Native mac_cfg_ps_open_stru from Huawei's MP13 source:
         * control type HOST (0), then switch OFF (0) or ON (1). */
        bky_wifi_station_cfg(p,sequence,232,2);
        p[68]=0;p[69]=(unsigned char)(operation==BKY_WIFI_POWER_SAVE_ON);
        return 6;
    }
    unsigned char ht[40];unsigned use_ht=bky_wifi_ht20(bss,ht);
    if(use_ht && link && link->associated) {
        use_ht=link->ht && link->resp_bytes>=6 &&
            bky_wifi_ht20_ies(link->response+6,link->resp_bytes-6,0,ht);
    }
    if(phy) {
        use_ht=phy->protocol==5 || phy->protocol==6;
        for(unsigned n=0;n<40;n++)ht[n]=phy->ht[n];
    }
    unsigned protocol=use_ht?5:bky_wifi_legacy_protocol(bss),count=bky_wifi_rates(bss,rates);
    if(phy && use_ht)protocol=phy->protocol;
    if(!count)return -141;
    if(operation==BKY_WIFI_RATES) {
        bky_wifi_station_cfg(p,sequence,101,24);
        p[69]=(unsigned char)protocol;p[70]=bky_wifi_channel(bss->channel)->band;p[73]=bss->channel;
        if(phy)p[71]=(unsigned char)phy->bandwidth;
        return 28;
    }
    unsigned state=operation==BKY_WIFI_JOIN_STATE?7:operation==BKY_WIFI_AUTH_STATE?8:
        operation==BKY_WIFI_AUTH_DONE?10:operation==BKY_WIFI_ASSOC_STATE?11:
        operation==BKY_WIFI_UP?1:operation==BKY_WIFI_IDLE?4:0;
    if(state){bky_wifi_station_cfg(p,sequence,115,1);p[68]=(unsigned char)state;return 5;}
    if(operation==BKY_WIFI_DELETE) {
        bky_wifi_config_packet(p,3,sequence,12,1);p[61]=7;
        p[64]=1;
        for(unsigned n=0;n<6;n++)p[66+n]=bss->bssid[n];
        p[72]=1; /* MAC_AP_TYPE_NORMAL */
        return 12;
    }
    if(!link)return -141;
    if(operation==BKY_WIFI_NOTIFY_ALG) {
        /* Original hmac_user_add_notify_alg_15, after UP: attach the peer
         * to DMAC's algorithms. Legacy peer has zero HT/VHT handles. */
        if(!link->associated || !link->aid || link->aid>2007)return -141;
        bky_wifi_config_packet(p,2,sequence,80,1);p[61]=7;
        for(unsigned n=64;n<144;n++)p[n]=0;
        p[64]=1;p[72]=(unsigned char)link->aid;p[73]=(unsigned char)(link->aid>>8);
        if(use_ht)for(unsigned n=0;n<40;n++)p[100+n]=ht[n];
        if(phy && phy->protocol==6)for(unsigned n=0;n<20;n++)p[80+n]=phy->vht[n];
        return 80;
    }
    if(operation==BKY_WIFI_ASSOC) {
        unsigned char body[256];unsigned bytes=bky_wifi_assoc_body_phy(body,bss,&link->profile,phy);
        if(!bytes || !own || (own[0]&1))return -141;
        bky_hcc_packet(p,0,sequence,bytes);p[0]=0;p[2]=1;p[6]=7;p[8]=0x10;
        p[13]=(unsigned char)(24+bytes);p[14]=(unsigned char)((24+bytes)>>8);p[18]=1;
        for(unsigned n=0;n<6;n++){p[32+n]=bss->bssid[n];p[38+n]=own[n];p[44+n]=bss->bssid[n];}
        for(unsigned n=0;n<4;n++)p[52+n]=own[2+n];
        for(unsigned n=0;n<6;n++)p[56+n]=bss->bssid[n];
        for(unsigned n=0;n<bytes;n++)p[64+n]=body[n];
        return (int)bytes;
    }
    if(operation==BKY_WIFI_USER_AUTH || operation==BKY_WIFI_USER_ASSOC) {
        bky_wifi_station_cfg(p,sequence,2002,4);p[68]=1;
        p[70]=(unsigned char)(operation==BKY_WIFI_USER_AUTH?1:3);return 8;
    }
    if(operation==BKY_WIFI_USER_CAP) {
        bky_wifi_station_cfg(p,sequence,2007,20);p[76]=1;if(use_ht)p[68]=2;return 24;
    }
    if(operation==BKY_WIFI_USER_INFO) {
        bky_wifi_station_cfg(p,sequence,2001,16);p[68]=1;
        if(use_ht){p[70]=ht[1];p[71]=ht[2];}
        p[72]=p[73]=p[74]=(unsigned char)protocol;p[79]=3;
        if(phy)p[75]=p[76]=p[77]=(unsigned char)(phy->width_mhz==80?2:phy->width_mhz==40?1:0);
        return 20;
    }
    if(operation==BKY_WIFI_USER_RATE) {
        bky_wifi_station_cfg(p,sequence,2005,124);p[68]=1;
        p[176]=(unsigned char)count;
        for(unsigned n=0;n<count;n++)p[177+n]=rates[n]&127;
        if(use_ht)for(unsigned n=0;n<40;n++)p[136+n]=ht[n];
        if(phy && phy->protocol==6)for(unsigned n=0;n<20;n++)p[116+n]=phy->vht[n];
        p[189]=(unsigned char)protocol;return 128;
    }
    if(operation==BKY_WIFI_NSS) {
        bky_wifi_station_cfg(p,sequence,524,8);p[68]=1;
        if(phy)p[70]=p[71]=(unsigned char)(phy->nss?phy->nss-1:0);
        else if(use_ht && ht[7])p[70]=p[71]=1;
        return 12;
    }
    if(operation==BKY_WIFI_VAP_INFO) {
        if(!link->aid || link->aid>2007)return -141;
        bky_wifi_station_cfg(p,sequence,119,8);p[68]=(unsigned char)link->aid;p[69]=(unsigned char)(link->aid>>8);return 12;
    }
    if(operation==BKY_WIFI_PORT_INIT) {
        bky_wifi_station_cfg(p,sequence,2004,6);
        for(unsigned n=0;n<6;n++)p[68+n]=bss->bssid[n];return 10;
    }
    if(operation==BKY_WIFI_ADD_KEY || operation==BKY_WIFI_DEL_KEY) {
        if(!key || !link->associated || link->profile.cipher!=4 || key->index>3 ||
           key->pairwise>1 || key->sequence_bytes>16)return -141;
        unsigned bytes=operation==BKY_WIFI_ADD_KEY?68:8;
        bky_wifi_station_cfg(p,sequence,operation==BKY_WIFI_ADD_KEY?120:122,bytes);
        p[68]=(unsigned char)key->index;p[69]=(unsigned char)key->pairwise;
        if(key->pairwise)for(unsigned n=0;n<6;n++)p[70+n]=bss->bssid[n];
        if(operation==BKY_WIFI_ADD_KEY) {
            for(unsigned n=0;n<16;n++)p[76+n]=key->material[n];
            for(unsigned n=0;n<key->sequence_bytes;n++)p[108+n]=key->sequence[n];
            p[124]=16;p[128]=(unsigned char)key->sequence_bytes;
            p[132]=4;p[133]=172;p[134]=15;
        }
        return (int)(bytes+4);
    }
    return -141;
}
static int bky_wifi_station_link_packet(volatile unsigned char p[512],unsigned sequence,
    const struct bky_wifi_bss *bss,const unsigned char own[6],unsigned operation,
    const struct bky_wifi_link *link,const struct bky_wifi_key *key)
{return bky_wifi_station_link_packet_phy(p,sequence,bss,own,operation,link,key,0);}
#endif
