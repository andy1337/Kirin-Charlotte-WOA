/* SPDX-License-Identifier: GPL-2.0-only
 * Ordinary receiver Block Ack: bounded32-MPDU windows, no A-MSDU.
 * Native MP13 owns RF acknowledgements; host reorders completed MSDUs.
 */
#ifndef BKY_HI1105_BA_H
#define BKY_HI1105_BA_H
#include "hi1105-data.h"
#define BKY_WIFI_BA_WINDOW 32u
struct bky_wifi_ba_tid {
    unsigned active,head,start,window,token,timeout,pending,status,generation,initiator,policy;
    unsigned mask;
    unsigned long long deadline_ms;
    struct bky_wifi_ethernet rx[BKY_WIFI_BA_WINDOW];
};
struct bky_wifi_ba {
    unsigned long long now_ms;
    unsigned accepted,responses,syncs,duplicate,old,expired,skipped,bars,amsdu_rejected;
    struct bky_wifi_ethernet input;
    struct bky_wifi_ba_tid tid[8];
};
static void bky_wifi_ba_pop(struct bky_wifi_ba *ba,struct bky_wifi_data *data,struct bky_wifi_ba_tid *t)
{
    unsigned bit=1u<<(t->head%BKY_WIFI_BA_WINDOW);
    if(t->mask&bit) {
        if(data->tail-data->head<BKY_WIFI_RX_SLOTS) {
            data->rx[data->tail++%BKY_WIFI_RX_SLOTS]=t->rx[t->head%BKY_WIFI_BA_WINDOW];data->received++;
        } else data->dropped++;
        t->mask&=~bit;
    } else ba->skipped++;
    t->head=(t->head+1)&4095;
}
static void bky_wifi_ba_release(struct bky_wifi_ba *ba,struct bky_wifi_data *data,struct bky_wifi_ba_tid *t)
{
    while(t->mask&(1u<<(t->head%BKY_WIFI_BA_WINDOW)))bky_wifi_ba_pop(ba,data,t);
    if(!t->mask)t->deadline_ms=0;
    else if(!t->deadline_ms)t->deadline_ms=ba->now_ms+40;
}
static void bky_wifi_ba_flush(struct bky_wifi_ba *ba,struct bky_wifi_data *data,struct bky_wifi_ba_tid *t)
{
    for(unsigned n=0;n<BKY_WIFI_BA_WINDOW && t->mask;n++)bky_wifi_ba_pop(ba,data,t);
    t->deadline_ms=0;
}
static void bky_wifi_ba_expire(struct bky_wifi_ba *ba,struct bky_wifi_data *data)
{
    for(unsigned n=0;n<8;n++) {
        struct bky_wifi_ba_tid *t=&ba->tid[n];
        if(t->active && t->mask && t->deadline_ms && ba->now_ms>=t->deadline_ms) {
            ba->expired++;
            for(unsigned k=0;k<BKY_WIFI_BA_WINDOW && t->mask &&
                !(t->mask&(1u<<(t->head%BKY_WIFI_BA_WINDOW)));k++)bky_wifi_ba_pop(ba,data,t);
            t->deadline_ms=0;bky_wifi_ba_release(ba,data,t);
        }
    }
}
static int bky_wifi_ba_manage(struct bky_wifi_ba *ba,struct bky_wifi_data *data,
    const struct bky_wifi_link *link,const volatile unsigned char *body,unsigned bytes)
{
    if(bytes<2 || body[0]!=3 || !link->associated || !link->ht)return 0;
    if(body[1]==0 && bytes>=9) {
        unsigned parameter=bky_bss_le16(body+3),tid=(parameter>>2)&15;
        if(tid>=8)return 0;
        struct bky_wifi_ba_tid *t=&ba->tid[tid];
        unsigned start=(bky_bss_le16(body+7)>>4)&4095;
        if(!(t->active && t->token==body[2] && t->start==start)) {
            bky_wifi_ba_flush(ba,data,t);t->active=0;t->head=t->start=start;
            unsigned window=parameter>>6;if(!window)window=64;
            t->window=window<BKY_WIFI_BA_WINDOW?window:BKY_WIFI_BA_WINDOW;
            t->token=body[2];t->timeout=bky_bss_le16(body+5);
            t->policy=(parameter>>1)&1;
            t->status=(!(parameter&2) || !ba->now_ms)?37:0;
            t->active=!t->status;ba->accepted+=t->active;
        }
        t->pending=1;t->generation++;return 1;
    }
    if(body[1]==2 && bytes>=6) {
        unsigned parameter=bky_bss_le16(body+2),tid=parameter>>12;
        if(tid>=8)return 0;
        struct bky_wifi_ba_tid *t=&ba->tid[tid];
        t->initiator=(parameter>>11)&1;
        if(t->initiator){bky_wifi_ba_flush(ba,data,t);t->active=0;}
        t->pending=2;t->generation++;return 1;
    }
    return 0;
}
static int bky_wifi_ba_rx(struct bky_wifi_ba *ba,struct bky_wifi_data *data,
    const struct bky_wifi_link *link,const volatile unsigned char *p,unsigned bytes)
{
    /* Decode/validate before reading QoS fields or touching a reorder slot. */
    if(!bky_wifi_data_decode(&ba->input,link,p,bytes))return 0;
    unsigned header=ba->input.header_bytes;
    unsigned tid=header==26?ba->input.header[24]&15:8;
    if(header==26 && (ba->input.header[24]&128)){ba->amsdu_rejected++;return 0;}
    if(tid>=8 || !ba->tid[tid].active || (ba->input.header[4]&1)) {
        if(data->tail-data->head==BKY_WIFI_RX_SLOTS){data->dropped++;return 0;}
        data->rx[data->tail++%BKY_WIFI_RX_SLOTS]=ba->input;data->received++;return 1;
    }
    struct bky_wifi_ba_tid *t=&ba->tid[tid];
    unsigned sequence=bky_bss_le16(ba->input.header+22)>>4,delta=(sequence-t->head)&4095;
    if(delta>=2048){ba->old++;return 1;}
    if(delta>=t->window) {
        unsigned move=delta-t->window+1;
        for(unsigned k=0;k<move && k<BKY_WIFI_BA_WINDOW;k++)bky_wifi_ba_pop(ba,data,t);
        if(move>BKY_WIFI_BA_WINDOW)t->head=(sequence-t->window+1)&4095;
        t->deadline_ms=0;
    }
    unsigned bit=1u<<(sequence%BKY_WIFI_BA_WINDOW);
    if(t->mask&bit){ba->duplicate++;return 1;}
    t->rx[sequence%BKY_WIFI_BA_WINDOW]=ba->input;t->mask|=bit;
    bky_wifi_ba_release(ba,data,t);return 1;
}
static int bky_wifi_ba_bar(struct bky_wifi_ba *ba,struct bky_wifi_data *data,
    const volatile unsigned char *body,unsigned bytes)
{
    if(bytes<4)return 0;
    unsigned control=bky_bss_le16(body),tid=control>>12;
    if(tid>=8 || (control&6)!=4 || !ba->tid[tid].active)return 0;
    struct bky_wifi_ba_tid *t=&ba->tid[tid];
    unsigned start=bky_bss_le16(body+2)>>4,move=(start-t->head)&4095;
    if(move>=2048)return 0;
    for(unsigned k=0;k<move && k<BKY_WIFI_BA_WINDOW;k++)bky_wifi_ba_pop(ba,data,t);
    if(move>BKY_WIFI_BA_WINDOW)t->head=start;
    t->deadline_ms=0;bky_wifi_ba_release(ba,data,t);ba->bars++;return 1;
}
static unsigned bky_wifi_ba_packet(volatile unsigned char *p,unsigned sequence,
    const struct bky_wifi_link *link,unsigned tid,const struct bky_wifi_ba_tid *t)
{
    if(tid>=8 || !t->pending)return 0;
    if(t->pending==2) {
        for(unsigned n=0;n<96;n++)p[n]=0;
        p[1]=(unsigned char)sequence;p[2]=56;p[4]=2;p[61]=7;p[62]=4;p[63]=16;
        p[64]=3;p[65]=2;p[66]=1;p[71]=(unsigned char)tid;p[72]=(unsigned char)t->initiator;
        return 32;
    }
    for(unsigned n=0;n<108;n++)p[n]=0;
    p[1]=(unsigned char)sequence;p[2]=1;p[3]=0x90;p[4]=2;
    p[6]=7;p[8]=16;p[10]=1;p[11]=1;p[13]=65;p[16]=(unsigned char)tid;p[18]=1;
    p[28]=0xd0;
    for(unsigned n=0;n<6;n++){p[32+n]=link->peer[n];p[38+n]=link->own[n];p[44+n]=link->peer[n];}
    p[64]=3;p[65]=1;p[66]=(unsigned char)t->token;p[67]=(unsigned char)t->status;
    unsigned parameter=(t->policy<<1)|(tid<<2)|(t->window<<6);
    p[69]=(unsigned char)parameter;p[70]=(unsigned char)(parameter>>8);
    /* Native32-byte DMAC action context, after33-byte MAC/action frame. */
    p[73]=3;p[74]=1;p[75]=1;p[77]=33;p[79]=24;p[80]=(unsigned char)tid;
    p[82]=(unsigned char)t->status;p[83]=(unsigned char)t->start;p[84]=(unsigned char)(t->start>>8);
    p[85]=(unsigned char)t->window;p[89]=(unsigned char)t->timeout;p[90]=(unsigned char)(t->timeout>>8);
    p[91]=2;p[93]=(unsigned char)t->policy;p[94]=(unsigned char)tid; /* compressed,bounded LUT[0..7] */
    return 41;
}
#endif
