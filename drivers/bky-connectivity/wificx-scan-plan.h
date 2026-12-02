/* SPDX-License-Identifier: GPL-2.0-only
 * Windows 26100 WABIModel.xml scan containers -> board CN scan plan.
 * Native request layout: hd_event_scan.h. This module does no I/O.
 */
#ifndef BKY_WIFICX_SCAN_PLAN_H
#define BKY_WIFICX_SCAN_PLAN_H
#include "hi1105-bss.h"
#include "hi1105-scan.h"
struct bky_wifi_scan_plan {
    unsigned channels,type,repeat,live,trigger,active_ms,passive_ms,maximum_ms;
    unsigned ssid_count;
    unsigned char bssid[6],ssid_size[8],ssid[8][32];
};
/* 0 success, -1 invalid contract, -2 unsupported optional feature. */
static int bky_wifi_scan_plan_parse(const unsigned char *p,unsigned bytes,
                                    struct bky_wifi_scan_plan *plan)
{
    *plan=(struct bky_wifi_scan_plan){0};
    plan->type=3;plan->repeat=1;plan->active_ms=40;plan->passive_ms=120;plan->maximum_ms=4000;
    for(unsigned n=0;n<6;n++)plan->bssid[n]=0xff;
    unsigned seen=0,band_list=0;
    for(unsigned at=0;at<bytes;) {
        if(bytes-at<4)return -1;
        unsigned tag=bky_bss_le16(p+at),size=bky_bss_le16(p+at+2);
        if(size>bytes-at-4)return -1;
        const unsigned char *v=p+at+4;at+=size+4;
        if(tag==2) {
            if(size!=6 || (seen&1))return -1;
            for(unsigned n=0;n<6;n++)plan->bssid[n]=v[n];seen|=1;
        } else if(tag==0x3b) {
            if(size>32 || plan->ssid_count==8)return -1;
            /* This native ABI stores each SSID as a terminated char[36].
             * Binary names containing NUL need another firmware interface. */
            for(unsigned k=0;k<size;k++)if(!v[k])return -2;
            unsigned n=plan->ssid_count++;plan->ssid_size[n]=(unsigned char)size;
            for(unsigned k=0;k<size;k++)plan->ssid[n][k]=v[k];
        } else if(tag==6) {
            if(size!=10 || (seen&2))return -1;
            plan->repeat=v[0];plan->type=bky_bss_le32(v+1);plan->live=v[5];plan->trigger=bky_bss_le32(v+6);
            if(plan->type<1 || plan->type>3 || plan->live>1)return -1;
            seen|=2;
        } else if(tag==7) {
            if(size!=12 || (seen&4))return -1;
            unsigned active=bky_bss_le32(v),passive=bky_bss_le32(v+4),maximum=bky_bss_le32(v+8);
            if(active)plan->active_ms=active;
            if(passive)plan->passive_ms=passive;
            if(maximum)plan->maximum_ms=maximum;
            seen|=4;
        } else if(tag==0x2c) {
            unsigned band=0,mask=0,found=0;band_list=1;
            for(unsigned k=0;k<size;) {
                if(size-k<4)return -1;
                unsigned t=bky_bss_le16(v+k),n=bky_bss_le16(v+k+2);k+=4;
                if(n>size-k)return -1;
                if(t==0x39) {
                    if(n!=4 || (found&1))return -1;
                    band=bky_bss_le32(v+k);found|=1;
                } else if(t==0x41) {
                    if(n%4 || (found&2))return -1;
                    for(unsigned j=0;j<n;j+=4) {
                        unsigned channel=bky_bss_le32(v+k+j);
                        for(unsigned c=0;c<BKY_WIFI_CHANNEL_COUNT;c++)
                            if(bky_wifi_channels[c].number==channel)mask|=1u<<c;
                    }
                    found|=2;
                } else return -2;
                k+=n;
            }
            if(found!=3 || (band!=1 && band!=2))return -2;
            for(unsigned c=0;c<BKY_WIFI_CHANNEL_COUNT;c++)
                if((unsigned)bky_wifi_channels[c].band+1==band && (mask&(1u<<c)))plan->channels|=1u<<c;
        } else {
            /* Vendor probe IEs/6GHz need their own native serialization. */
            return -2;
        }
    }
    if(!band_list)plan->channels=(1u<<BKY_WIFI_CHANNEL_COUNT)-1;
    if(plan->type==1)for(unsigned c=0;c<BKY_WIFI_CHANNEL_COUNT;c++) {
        unsigned channel=bky_wifi_channels[c].number;
        if(channel>=52 && channel<=144)plan->channels&=~(1u<<c);
    }
    if(!plan->channels || plan->active_ms>1000 || plan->passive_ms>1000 || plan->maximum_ms>120000)return -1;
    /* Firmware requires a positive multiple of10ms. */
    plan->active_ms=((plan->active_ms+9)/10)*10;
    plan->passive_ms=((plan->passive_ms+9)/10)*10;
    return 0;
}
/* One bounded scan visit (at most two channels) lets the Windows worker
 * service data/cancellation between visits. DFS is always passive.
 * Return the next board-table cursor, or26 when the plan is exhausted. */
static unsigned bky_wifi_scan_plan_request(const struct bky_wifi_scan_plan *plan,
    unsigned cursor,unsigned associated,struct bky_wifi_scan_request *request)
{
    *request=(struct bky_wifi_scan_request){0};
    request->bss_type=1;request->bssid_count=1;request->max_visits=1;
    request->function=11;request->vap=1;
    for(unsigned n=0;n<6;n++)request->bssids[0][n]=plan->bssid[n];
    while(cursor<BKY_WIFI_CHANNEL_COUNT && !(plan->channels&(1u<<cursor)))cursor++;
    if(cursor==BKY_WIFI_CHANNEL_COUNT)return cursor;
    unsigned band=bky_wifi_channels[cursor].band;
    unsigned dfs=bky_wifi_channels[cursor].number>=52 && bky_wifi_channels[cursor].number<=144;
    unsigned active=plan->type!=2 && !dfs;
    request->scan_type=(unsigned char)active;
    request->dwell_ms=(unsigned short)(active?plan->active_ms:plan->passive_ms);
    request->ssid_count=(unsigned char)plan->ssid_count;
    for(unsigned n=0;n<plan->ssid_count;n++)
        for(unsigned k=0;k<plan->ssid_size[n];k++)request->ssids[n][k]=plan->ssid[n][k];
    if(active) {
        if(!request->ssid_count)request->ssid_count=1; /* ordinary wildcard */
        request->probe_count=request->ssid_count;
    }
    if(associated) {
        request->mode=1;request->return_home=1;
        request->interval=(unsigned char)(plan->ssid_count>1?3:6);request->home_ms=110;
    }
    while(cursor<BKY_WIFI_CHANNEL_COUNT && request->channel_count<2) {
        const struct bky_wifi_channel *c=&bky_wifi_channels[cursor];
        if(!(plan->channels&(1u<<cursor))){cursor++;continue;}
        unsigned channel_dfs=c->number>=52 && c->number<=144;
        if(c->band!=band || channel_dfs!=dfs)break;
        unsigned n=request->channel_count++;
        request->channels[n].number=c->number;request->channels[n].band=c->band;
        request->channels[n].index=c->index;cursor++;
    }
    return cursor;
}
#endif
