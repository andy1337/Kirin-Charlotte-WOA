/* SPDX-License-Identifier: GPL-2.0-only
 * Bounded native host-MAC control diagnostic, after a successful HCC loop.
 * Uses pinned RX pages and separate, never-reused native initialization TX pages.
 * No RF scan, association, register query, or arbitrary firmware command API.
 */
#ifndef BKY_PCIE_HI1105_WIFI_CONFIG_H
#define BKY_PCIE_HI1105_WIFI_CONFIG_H
#include "pcie-hi1105-hcc-probe.h"
#include "pcie-hi1105-message.h"
#include "hi1105-bky-customization.h"
#include "hi1105-bky-cold-init.h"
#include "pcie-hi1105-edma-completion.h"
#include "hi1105-bss.h"
#include "hi1105-link.h"
#include "hi1105-data.h"
#include "hi1105-ba.h"
#include "hi1105-station-info.h"
/* Original MP15 uploads two RF records, 22972 bytes each, excluding their
 * host-only dog tags. Keep the first complete real upload for diagnostics;
 * never feed saved or manufactured coefficients back to the firmware. */
struct bky_wifi_calibration {
    unsigned rf,sequence,bytes,errors,packets;
    unsigned char native[2][22976];
};
struct bky_wifi_config_result {
    struct bky_edma_completion completion;
    struct bky_wifi_bss_cache bss;
    unsigned stage,tx_rd,tx_wr,rx_rd,wait_ms,packets,events,rx_count;
    unsigned version_received,version,version_event,guard_ok,bme_restored;
    unsigned service_vap_sent,customization_sent,wlan_ready,control_count,control_messages[32];
    unsigned cold_sent,cold_total,cold_type,cold_sub,cold_cfg,ready_wait_ms;
    unsigned scan_prepared,scan_requested,scan_complete,scan_status,scan_reports;
    unsigned scan_rounds,scan_successes;
    unsigned scan_raw_bands[3],scan_rejected_bands[3],scan_other_scope;
    unsigned long long scan_cookie;
    unsigned scan_stale_completions,scan_active_band,scan_chan_invalid;
    unsigned scan_chan_mask[2],scan_chan_valid[2],scan_chan_time_us[2],scan_chan_rx_us[2];
    unsigned scan_channel_count;unsigned char scan_channels[43];
    unsigned ba_actions[3];
    unsigned station_prepared,station_sent,next_sequence,join_prepared,join_sent;
    unsigned char station_address[6];
    /* DMA-page lifetime, independent of per-association FIFO/counters. */
    unsigned data_prepared;
    unsigned long long data_device_ticks,data_guard_ticks;
    unsigned long long idle_guard_ms;
    unsigned guard_dirty[8],guard_cursor;
    unsigned dma_running,run_rc_command,run_ep_command;
    unsigned data_reports,data_rejected,native_rx_types[15];
    /* Completed packet snapshot in ordinary private host memory. DMA pages
     * stay uncached and completion-owned; aligned scalar reads avoid1500
     * separate uncached byte transactions before decoding each MSDU. */
    unsigned long long data_snapshot[203];
    unsigned char last_data_header[64];
    unsigned station_operations[32],peer_sent,auth_waiting,auth_reply,auth_status,mgmt_reports;
    unsigned char auth_peer[6],auth_own[6];
    struct bky_wifi_link link;
    struct bky_wifi_data data;
    struct bky_wifi_ba ba;
    struct bky_wifi_calibration calibration;
    struct bky_wifi_station_info info;
    unsigned rx_pending_pages,rx_pending_polls,rx_pending_recovered,rx_empty_drops,rx_invalid_drops;
    unsigned hcc_main_count[6];
    unsigned scan_report_length[8];unsigned char scan_report_prefix[8][96];
    unsigned char seen[BKY_HCC_RX_COUNT];
    unsigned gerror,event_prod,headers[BKY_HCC_RX_COUNT],nest[BKY_HCC_RX_COUNT],sub[BKY_HCC_RX_COUNT];
    unsigned vaps[BKY_HCC_RX_COUNT],cfgid[BKY_HCC_RX_COUNT],length[BKY_HCC_RX_COUNT];
};
static unsigned bky_wifi_config_u32(const volatile unsigned char *p)
{return (unsigned)p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);}
static unsigned long long bky_wifi_config_u64(const volatile unsigned char *p)
{return bky_wifi_config_u32(p)|((unsigned long long)bky_wifi_config_u32(p+4)<<32);}
static void bky_wifi_calibration_observe(struct bky_wifi_calibration *r,
                                        const volatile unsigned char *p,unsigned bytes)
{
    if(r->rf>=2)return;
    if(bytes!=1560 || bky_wifi_config_u32(p)!=r->sequence || r->sequence>=15 || r->bytes>=22972) {
        r->errors++;return;
    }
    unsigned copy=22972-r->bytes;if(copy>1556)copy=1556;
    for(unsigned n=0;n<copy;n++)r->native[r->rf][4+r->bytes+n]=p[4+n];
    r->bytes+=copy;r->sequence++;r->packets++;
    if(r->bytes==22972){r->rf++;r->sequence=r->bytes=0;}
}
static void bky_wifi_snapshot_pair(unsigned long long *destination,const volatile unsigned long long *source)
{
#if defined(__aarch64__)
    unsigned long long low,high;
    __asm__ __volatile__("ldp %0, %1, [%2]" : "=r"(low),"=r"(high) : "r"(source) : "memory");
    destination[0]=low;destination[1]=high;
#else
    destination[0]=source[0];destination[1]=source[1];
#endif
}
static int bky_wifi_send_ring(const struct bky_hcc_io *io,unsigned table,unsigned base,
                                  unsigned size,unsigned iova,unsigned bytes,struct bky_hcc_result *r,
                                  struct bky_edma_completion *completion,unsigned ring)
{
    /* HOST_CRX uses DATA_HI_QUEUE: native high-priority H2D ring index1.
     * The HCC loop diagnostic separately uses normal H2D ring index2. */
    unsigned rd,wr=r->tx_wr;
    for(unsigned ms=0;;ms++) {
        int done=bky_edma_service(io,completion);if(done)return done;
        rd=io->reg.read(io->reg.context,table+ring*32+8);
        if((rd&15) || wr-rd>size)return -121;
        if(wr-rd<=size-16)break;
        if(ms==100)return -121;
        io->reg.delay_us(io->reg.context,1000);
    }
    unsigned at=base+(wr&(size-1));
    unsigned page=(iova-0x80000000u)>>12;
    if(page<16)completion->tx_mask|=1u<<page;
    else if(page>=0x90 && page-0x90==completion->cold_published)completion->cold_published++;
    else return -136;
    int ownership=bky_edma_tx_publish_ring(completion,page,ring==2?0:1);if(ownership)return ownership;
    /* Native pcie_edma_host.c rounds DMA payload lengths up to four bytes.
     * HCC pay_len retains its logical size (CREATE_CFG_VAP is two bytes).
     * Packet initialization already clears the trailing DMA padding. */
    io->reg.write(io->reg.context,at,(bytes+3u)&~3u);io->reg.write(io->reg.context,at+4,0x4321);
    io->reg.write(io->reg.context,at+8,iova);io->reg.write(io->reg.context,at+12,0);
    r->tx_wr=wr+16;r->published=1;io->reg.write(io->reg.context,table+ring*32+12,r->tx_wr);
    if(io->reg.read(io->reg.context,table+ring*32+12)!=r->tx_wr)return -121;
    unsigned doorbell;if(!bky_wifi_translate(0x400072d4,4,&doorbell))return -120;
    io->reg.write(io->reg.context,doorbell,0x20);return 0;
}
static int bky_wifi_config_send(const struct bky_hcc_io *io,unsigned table,unsigned base,
    unsigned size,unsigned iova,unsigned bytes,struct bky_hcc_result *r,struct bky_edma_completion *completion)
{return bky_wifi_send_ring(io,table,base,size,iova,bytes,r,completion,1);}
static void bky_wifi_config_packet(volatile unsigned char *p,unsigned subtype,unsigned seq,unsigned bytes,unsigned vap)
{
    bky_hcc_packet(p,0,seq,bytes);
    /* Native packed frw_hcc_extend_hdr is THREE bytes despite its 4B comment.
     * HCC pad_hdr=59-3, payload remains at byte64, chip/device zero.
     * HOST_CRX=1, CREATE_CFG_VAP=1, SYN_CFG=2, GET_VERSION=375.
     */
    p[0]=0;p[2]=56;p[61]=1;p[62]=(unsigned char)subtype;p[63]=(unsigned char)(vap<<4);
    if(subtype==2){p[64]=0x77;p[65]=1;}
}
static void bky_wifi_config_add_vap(volatile unsigned char *p)
{
    /* Original ARM64 wal_init_wlan_vap_15 sends a24-byte ADD_VAP100 body.
     * HMAC targets new service VAP1; station=1, cfgVAP0, group user0, HAL0.
     * Optional capabilities stay zero. The host-only netdev pointer is zero.
     * No START_VAP, scan or RF transmission is requested here. */
    bky_wifi_config_packet(p,2,7,28,1);
    p[64]=100;p[65]=0;p[66]=24;p[67]=0;
    p[68]=1;p[72]=1;p[79]=1;
}
static void bky_wifi_custom_packet(volatile unsigned char *p,unsigned subtype,unsigned seq,
                                    const unsigned char *data,unsigned bytes)
{
    bky_hcc_packet(p,0,seq,bytes);
    for(unsigned n=128;n<416;n++)p[n]=0;
    p[0]=(unsigned char)(0x40|subtype);
    for(unsigned n=0;n<bytes;n++)p[64+n]=data[n];
}
static void bky_wifi_cold_packet(volatile unsigned char *p,unsigned index)
{
    const struct bky_wifi_cold_frame *frame=&bky_wifi_cold[index];
    bky_wifi_config_packet(p,frame->sub,6+index,frame->bytes,0);
    p[61]=(unsigned char)frame->type;
    for(unsigned n=128;n<64+((frame->bytes+3u)&~3u);n++)p[n]=0;
    for(unsigned n=0;n<frame->bytes;n++)p[64+n]=frame->data[n];
}
static int bky_wifi_config_controls(const struct bky_hcc_io *io,unsigned table,
                                     unsigned base,unsigned size,unsigned *rd,
                                     struct bky_wifi_config_result *r)
{
    unsigned wr=io->reg.read(io->reg.context,table+3*32+12);
    if((wr&3) || wr-*rd>size)return -134;
    while(wr!=*rd && r->control_count<32) {
        unsigned message=io->reg.read(io->reg.context,base+(*rd&(size-1)));
        r->control_messages[r->control_count++]=message;
        if(message==0)r->wlan_ready=1; /* Native D2H_MSG_WLAN_READY. */
        *rd+=4;io->reg.write(io->reg.context,table+3*32+8,*rd);
        if(io->reg.read(io->reg.context,table+3*32+8)!=*rd)return -134;
    }
    return 0;
}
static void bky_wifi_config_scan(const struct bky_hcc_io *io,unsigned char *pool,
                                  struct bky_wifi_config_result *r)
{
    for(unsigned n=0;n<r->rx_count;n++) {
        /* A posted address or a changed header alone is not completion.
         * Ownership transfers only through the native ordered EDMA FIFO. */
        if(r->seen[n] || r->completion.rx_owner[n]!=2)continue;
        unsigned guard_page=(BKY_HCC_RX_START>>12)+n;
        r->guard_dirty[guard_page>>5]|=1u<<(guard_page&31);
        volatile unsigned char *p=pool+BKY_HCC_RX_START+n*4096;
        io->sync(io->reg.context,(void *)p,4096);
        unsigned header=bky_wifi_config_u32(p);
        if(header==0xa5a5a5a5) {
            /* Native oal_pcie_rx_databuf_verify_fix waits up to2000 reads
             * for DDR visibility after completion, then drops the empty
             * packet and releases its buffer. Our pool is PAGE_NOCACHE;
             * sync supplies the barrier without creating a cached alias. */
            r->rx_pending_pages++;
            for(unsigned retry=0;retry<2000 && header==0xa5a5a5a5;retry++) {
                io->sync(io->reg.context,(void *)p,4096);
                header=bky_wifi_config_u32(p);r->rx_pending_polls++;
            }
            if(header==0xa5a5a5a5){r->rx_empty_drops++;r->seen[n]=1;continue;}
            r->rx_pending_recovered++;
        }
        unsigned len=bky_hcc_u16(p+3)>>4,pad=(p[3]>>2)&3,ext=5u+p[2];
        /* OAM/CHR/test HCC messages have pad_hdr59 and NO FRW extension.
         * Consume their valid completed pages too, otherwise firmware logs
         * eventually exhaust RX while the station is still scanning. */
        if(ext>64 || len>1560 || len+pad>1560){r->rx_invalid_drops++;r->seen[n]=1;continue;}
        /* Require the same header on separate polling iterations, then read
         * it again across a barrier. The separate refill stage can repost
         * a page only after both native completion and host consumption. */
        if(r->headers[n]!=header){r->headers[n]=header;continue;}
        io->sync(io->reg.context,(void *)p,4096);
        if(header!=bky_wifi_config_u32(p))continue;
        r->seen[n]=1;r->packets++;
        if((p[0]>>4)<6)r->hcc_main_count[p[0]>>4]++;
        if(p[0]!=0 || ext>61)continue;
        r->nest[n]=p[ext];r->sub[n]=p[ext+1];r->vaps[n]=p[ext+2]>>4;r->length[n]=len;r->events++;
        if(r->nest[n]<15)r->native_rx_types[r->nest[n]]++;
        unsigned at=64+pad;
        if(r->nest[n]==13 && r->sub[n]==2 && !r->vaps[n] && !(p[ext+2]&15)) {
            bky_wifi_calibration_observe(&r->calibration,p+at,len);continue;
        }
        if(r->nest[n]==6) {
            r->data_reports++;
            unsigned bytes=64+len+pad,words=bytes/8;
            const volatile unsigned long long *source=(const volatile unsigned long long *)p;
            unsigned k=0;
            for(;k+8<=words;k+=8) {
                bky_wifi_snapshot_pair(r->data_snapshot+k,source+k);
                bky_wifi_snapshot_pair(r->data_snapshot+k+2,source+k+2);
                bky_wifi_snapshot_pair(r->data_snapshot+k+4,source+k+4);
                bky_wifi_snapshot_pair(r->data_snapshot+k+6,source+k+6);
            }
            for(;k<words;k++)r->data_snapshot[k]=source[k];
            unsigned char *snapshot=(unsigned char *)r->data_snapshot;
            for(unsigned k=words*8;k<bytes;k++)snapshot[k]=p[k];
            for(unsigned k=0;k<64;k++)r->last_data_header[k]=snapshot[k];
            if(r->sub[n] || r->vaps[n]!=1 || !bky_wifi_ba_rx(&r->ba,&r->data,&r->link,snapshot,bytes))r->data_rejected++;
            continue;
        }
        if(r->nest[n]==5 && r->sub[n]==1 && r->vaps[n]==1 && p[2]==1 && !pad &&
           len>=4 && (p[12]&63)==16 && bky_hcc_u16(p+13)>=20 && p[28]==0x84 &&
           !(p[29]&0x40) && r->link.associated) {
            unsigned same=1;
            for(unsigned k=0;k<6;k++)if(p[32+k]!=r->link.own[k] || p[38+k]!=r->link.peer[k])same=0;
            if(same)bky_wifi_ba_bar(&r->ba,&r->data,p+64,len);
            continue;
        }
        /* WLAN_CRX RX is1 (INIT is0); TX management uses WLAN_CTX sub0. */
        if(r->nest[n]==5 && r->sub[n]==1 && r->vaps[n]==1 && p[2]==1 && !pad &&
           len>=2 && (p[12]&63)==24 && bky_hcc_u16(p+13)>=26) {
            r->mgmt_reports++;
            if(r->auth_waiting && len>=6 && p[28]==0xb0 && !(p[29]&0x40)) {
                unsigned same=1;
                for(unsigned k=0;k<6;k++)if(p[32+k]!=r->auth_own[k] ||
                    p[38+k]!=r->auth_peer[k] || p[44+k]!=r->auth_peer[k])same=0;
                if(same && !bky_hcc_u16(p+64) && bky_hcc_u16(p+66)==2) {
                    r->auth_reply++;r->auth_status=bky_hcc_u16(p+68);
                    r->link.auth_bytes=6;r->link.auth_status=r->auth_status;
                    for(unsigned k=0;k<6;k++)r->link.auth_response[k]=p[64+k];
                }
            }
            unsigned same=1;
            for(unsigned k=0;k<6;k++)if(p[32+k]!=r->link.own[k] ||
                p[38+k]!=r->link.peer[k] || p[44+k]!=r->link.peer[k])same=0;
            if(same && r->link.associated && p[28]==0xd0 && !(p[29]&0x40) && len>=2 &&
               p[64]==3 && p[65]<3) {
                r->ba_actions[p[65]]++;
                bky_wifi_ba_manage(&r->ba,&r->data,&r->link,p+64,len);
            }
            if(same && len>=6 && r->link.assoc_waiting && p[28]==0x10 && !(p[29]&0x40)) {
                unsigned frame=bky_hcc_u16(p+13),body=frame-24;
                if(body<=len && body<=sizeof(r->link.response)) {
                    r->link.assoc_reply++;r->link.assoc_status=bky_hcc_u16(p+66);
                    r->link.aid=bky_hcc_u16(p+68)&0x3fff;
                    r->link.resp_bytes=body;
                    for(unsigned k=0;k<body;k++)r->link.response[k]=p[64+k];
                }
            }
            if(same && r->link.associated && (p[28]==0xa0 || p[28]==0xc0) && len>=2 && !(p[29]&0x40)) {
                r->link.associated=r->link.authorized=0;r->link.disconnected=1;
                r->link.reason=bky_hcc_u16(p+64);
            }
            continue;
        }
        /* Native FRW WLAN_CRX is5 (WLAN_DRX is6), not HOST_SDT_REG4.
         * Scan completion is the raw16-byte mac_scan_rsp, no cfg prefix. */
        if(r->scan_requested && r->nest[n]==5 && r->sub[n]==3) {
            unsigned band=p[16]>=1 && p[16]<=14?0:p[16]>=36?1:2;
            r->scan_raw_bands[band]++;
            if(r->vaps[n]!=1 || (p[ext+2]&15))r->scan_other_scope++;
        }
        if(r->scan_requested && r->nest[n]==5 && r->vaps[n]==1) {
            if(r->sub[n]==4 && len>=16) {
                if(bky_wifi_config_u64(p+at+8)!=r->scan_cookie) {
                    r->scan_stale_completions++;continue;
                }
                r->scan_complete=1;r->scan_status=p[at];continue;
            }
            if(r->sub[n]==6 && len>=48) {
                /* Native dmac_crx_chan_result: index,3 padding,44B stats.
                 * Count only a channel belonging to this exact band visit. */
                unsigned band=r->scan_active_band,index=p[at],channel=p[at+4],found=0,slot=0;
                if(band<2 && index<r->scan_channel_count && channel==r->scan_channels[index]) {
                    unsigned ordinal=0;
                    for(unsigned k=0;k<BKY_WIFI_CHANNEL_COUNT;k++)if(bky_wifi_channels[k].band==band) {
                        if(bky_wifi_channels[k].number==channel){found=1;slot=ordinal;}
                        ordinal++;
                    }
                }
                if(!found){r->scan_chan_invalid++;continue;}
                r->scan_chan_mask[band]|=1u<<slot;
                if(p[at+5])r->scan_chan_valid[band]|=1u<<slot;
                r->scan_chan_time_us[band]+=bky_wifi_config_u32(p+at+16);
                r->scan_chan_rx_us[band]+=bky_wifi_config_u32(p+at+36);
                continue;
            }
            if(r->sub[n]==3) {
                unsigned band=p[16]>=1 && p[16]<=14?0:p[16]>=36?1:2;
                unsigned ignored=r->bss.ignored;
                bky_wifi_bss_observe(&r->bss,p,1624);
                if(r->bss.ignored!=ignored)r->scan_rejected_bands[band]++;
                unsigned index=r->scan_reports++;
                if(index<8) {
                    r->scan_report_length[index]=len;
                    for(unsigned k=0;k<len && k<96;k++)r->scan_report_prefix[index][k]=p[at+k];
                }
                continue;
            }
        }
        if(len<4 || (p[ext+2]&15)!=0)continue;
        unsigned cfg=bky_hcc_u16(p+at),body=bky_hcc_u16(p+at+2);
        r->cfgid[n]=cfg;
        if(body>len-4)continue;
        if(r->nest[n]==4 && r->sub[n]==4 && r->vaps[n]==1 && cfg==483 && r->link.associated)
            bky_wifi_station_info_observe(&r->info,p+at+4,body);
        /* Native mac_board.c registers the config response table under
         * HOST_SDT_REG4/SYN_CFG4, cfg375, 12-byte atcmd event.
         * Only log the public DBB revision; no addresses or chip identifiers.
         */
        if(r->nest[n]==4 && r->sub[n]==4 && r->vaps[n]==1 && cfg==375 && body>=12) {
            r->version=bky_wifi_config_u32(p+at+4);r->version_event=p[at+14];
            if(r->version_event==2)r->version_received=1;
        }
    }
}
static unsigned long long bky_wifi_guard_pair_bad(const volatile unsigned long long *memory)
{
    unsigned long long low,high;
#if defined(__aarch64__)
    /* Integer registers only. The reserved RAM mapping is uncached; each
     * pair is16-byte aligned and wholly inside one protected page suffix. */
    __asm__ __volatile__("ldp %0, %1, [%2]" : "=r"(low),"=r"(high) : "r"(memory) : "memory");
#else
    low=memory[0];high=memory[1];
#endif
    return (low^0xa5a5a5a5a5a5a5a5ull)|(high^0xa5a5a5a5a5a5a5a5ull);
}
static unsigned bky_wifi_config_guard_pages(const unsigned char *pool,const struct bky_wifi_config_result *r,
                                           const unsigned *selected)
{
    /* Every protected byte is still checked. All allowed prefixes are
     * 4-byte aligned and the pool is page aligned. Peel a32-bit prefix when
     * necessary, then use aligned scalar64-bit reads. No SIMD or unaligned
     * memory accesses; every previously protected byte is still checked. */
    for(unsigned base=0;base<0x100000;base+=4096) {
        unsigned page=base>>12;
        if(selected && !(selected[page>>5]&(1u<<(page&31))))continue;
        unsigned used=base<6*4096?128:base<8*4096?416:0;
        if(r->scan_prepared && base==0x8000 && used<128)used=128;
        if(r->scan_prepared && base>=0x9000 && base<0x9000+r->scan_prepared*4096 && used<600)used=600;
        if(r->station_prepared && base==0xc000 && used<128)used=128;
        if(r->join_prepared && base==0xd000 && used<512)used=512;
        if(r->data_prepared && base==0xe000 && used<1624)used=1624;
        if(base>=BKY_HCC_RX_START && base<BKY_HCC_RX_START+r->rx_count*4096 && used<1624)used=1624;
        if(base>=BKY_WIFI_COLD_START && base<BKY_WIFI_COLD_START+BKY_WIFI_COLD_COUNT*4096) {
            unsigned bytes=64+((bky_wifi_cold[(base-BKY_WIFI_COLD_START)/4096].bytes+3u)&~3u);
            if(bytes<128)bytes=128;
            if(used<bytes)used=bytes;
        }
        if(used&7) {
            if(*(const volatile unsigned *)(pool+base+used)!=0xa5a5a5a5u)return 0;
            used+=4;
        }
        const volatile unsigned long long *memory=(const volatile unsigned long long *)(pool+base);
        unsigned at=used/8;
        if(at&1) {
            if(memory[at]!=0xa5a5a5a5a5a5a5a5ull)return 0;
            at++;
        }
        /* Independent scalar loads allow uncached RAM reads to overlap;
         * comparing only after each bounded group avoids serializing every
         * individual load behind a data-dependent branch. XOR each word
         * before OR-reducing, so any flipped bit remains detectable. */
        for(;at+16<=512;at+=16) {
            unsigned long long bad=0;
            for(unsigned n=0;n<16;n+=2)bad|=bky_wifi_guard_pair_bad(memory+at+n);
            if(bad)return 0;
        }
        for(;at<512;at++)if(memory[at]!=0xa5a5a5a5a5a5a5a5ull)return 0;
    }
    return 1;
}
static unsigned bky_wifi_config_guard(const unsigned char *pool,const struct bky_wifi_config_result *r)
{return bky_wifi_config_guard_pages(pool,r,0);}
static int bky_wifi_config_probe(const struct bky_hcc_io *io,unsigned char *pool,
                                  const struct bky_hcc_result *previous,
                                  struct bky_wifi_config_result *r)
{
    unsigned sharedreg,host,table,rx,tx,rr,rw,rs,tr,tw,ts,rc,ep,control[8],cb,cr,cs;
    struct bky_hcc_result send={0};int result=0;*r=(struct bky_wifi_config_result){0};
    if(!io || !io->sync || !pool || !previous || !previous->loop_received ||
       !previous->stop_received || !previous->guard_ok || !previous->bme_restored)return -130;
    if(io->reg.read(io->reg.context,0xee200024)!=13 ||
       (io->reg.read(io->reg.context,0xee080004)&3)!=3 ||
       io->reg.read(io->reg.context,0xee264610)!=0x1000e00 ||
       io->reg.read(io->reg.context,0xee264614)!=0x1000e00)return -130;
    rc=io->reg.read(io->reg.context,0xf8000004)&0xffff;
    ep=io->reg.read(io->reg.context,0xf8400004)&0xffff;
    if((rc&7)!=2 || (ep&7)!=2 || !bky_wifi_translate(0x400072e4,4,&sharedreg))return -130;
    unsigned shared=io->reg.read(io->reg.context,sharedreg);
    if(!shared || (shared&3) || !bky_wifi_translate(shared,4,&host) ||
       !bky_wifi_translate(io->reg.read(io->reg.context,host),352,&table))return -130;
    if(bky_hcc_ring(io,table,0,8,3,&rx,&rr,&rw,&rs) ||
       bky_hcc_ring(io,table,1,16,4,&tx,&tr,&tw,&ts) || tr!=tw ||
       io->reg.read(io->reg.context,table+72)!=previous->tx_wr ||
       io->reg.read(io->reg.context,table+76)!=previous->tx_wr ||
       !previous->rx_count || previous->rx_count>BKY_HCC_RX_COUNT ||
       rr!=previous->rx_rd || rw!=previous->rx_count*8 || rr>rw || rw-rr<16)return -130;
    for(unsigned n=0;n<8;n++)control[n]=io->reg.read(io->reg.context,table+3*32+4*n);
    if(bky_wifi_message_ring(control,&cb))return -130;
    cr=control[2];cs=control[4];r->rx_count=previous->rx_count;r->cold_total=BKY_WIFI_COLD_COUNT;
    r->completion.tx_mask=7;bky_edma_rx_init(&r->completion,previous->rx_count);
    for(unsigned n=0;n<r->rx_count;n++)if(previous->headers[n])r->seen[n]=1;
    volatile unsigned char *memory=pool;
    bky_wifi_config_packet(memory+0x3000,1,57,2,0);
    bky_wifi_config_add_vap(memory+0x4000);
    memory[0x4001]=58;
    bky_wifi_config_packet(memory+0x5000,2,59,4,1);
    bky_wifi_custom_packet(memory+0x6000,3,4,bky_wifi_private_ini,sizeof(bky_wifi_private_ini));
    bky_wifi_custom_packet(memory+0x7000,1,5,bky_wifi_standard_ini,sizeof(bky_wifi_standard_ini));
    for(unsigned n=0;n<BKY_WIFI_COLD_COUNT;n++)
        bky_wifi_cold_packet(memory+BKY_WIFI_COLD_START+n*4096,n);
    io->sync(io->reg.context,pool+BKY_WIFI_COLD_START,BKY_WIFI_COLD_COUNT*4096);
    io->sync(io->reg.context,pool+0x3000,0x41a0);r->stage=1;send.tx_wr=tw;
    io->reg.write(io->reg.context,0xf8000004,rc|4);
    io->reg.write(io->reg.context,0xf8400004,ep|4);
    if((io->reg.read(io->reg.context,0xf8000004)&7)!=6 ||
       (io->reg.read(io->reg.context,0xf8400004)&7)!=6){result=-132;goto stop;}
    result=bky_wifi_config_send(io,table,tx,ts,0x80006000,sizeof(bky_wifi_private_ini),&send,&r->completion);if(result)goto stop;
    r->stage=2;r->customization_sent=1;io->reg.delay_us(io->reg.context,50000);
    r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
    r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
    if(r->gerror || r->event_prod){result=-125;goto stop;}
    result=bky_wifi_config_send(io,table,tx,ts,0x80007000,sizeof(bky_wifi_standard_ini),&send,&r->completion);if(result)goto stop;
    r->stage=3;r->customization_sent=2;io->reg.delay_us(io->reg.context,50000);
    r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
    r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
    if(r->gerror || r->event_prod){result=-125;goto stop;}
    /* Follow the native cold-start order before CREATE_CFG_VAP: NVRAM,
     * regulatory/log/RF parameters,43 constant matrix frames, two per-RF
     * dynamic calibration parameters and DTS calibration. All are bounded
     * original serializers; no factory data or host pointers are invented.
     * Each TX page remains reserved and is published once until reset. */
    r->stage=4;
    for(unsigned n=0;n<BKY_WIFI_COLD_COUNT;n++) {
        const struct bky_wifi_cold_frame *frame=&bky_wifi_cold[n];
        r->cold_type=frame->type;r->cold_sub=frame->sub;
        r->cold_cfg=frame->type==1?(unsigned)frame->data[0]|((unsigned)frame->data[1]<<8):0;
        result=bky_wifi_config_send(io,table,tx,ts,0x80000000+BKY_WIFI_COLD_START+n*4096,frame->bytes,&send,&r->completion);
        if(result)goto stop;
        r->cold_sent=n+1;io->reg.delay_us(io->reg.context,1000);
        r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
        r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
        if(r->gerror || r->event_prod){result=-125;goto stop;}
        result=bky_wifi_config_controls(io,table,cb,cs,&cr,r);if(result)goto stop;
        bky_wifi_config_scan(io,pool,r);
    }
    for(unsigned ms=0;ms<5000 && !r->wlan_ready;ms++) {
        r->ready_wait_ms=ms;
        result=bky_edma_service(io,&r->completion);if(result)goto stop;
        r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
        r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
        if(r->gerror || r->event_prod){result=-125;goto stop;}
        result=bky_wifi_config_controls(io,table,cb,cs,&cr,r);if(result)goto stop;
        bky_wifi_config_scan(io,pool,r);io->reg.delay_us(io->reg.context,1000);
    }
    if(!r->wlan_ready){result=-135;goto stop;}
    r->stage=5;
    result=bky_wifi_config_send(io,table,tx,ts,0x80003000,2,&send,&r->completion);if(result)goto stop;
    r->stage=6;io->reg.delay_us(io->reg.context,50000);
    r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
    r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
    if(r->gerror || r->event_prod){result=-125;goto stop;}
    result=bky_wifi_config_send(io,table,tx,ts,0x80004000,28,&send,&r->completion);if(result)goto stop;
    r->stage=7;r->service_vap_sent=1;io->reg.delay_us(io->reg.context,50000);
    r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
    r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
    if(r->gerror || r->event_prod){result=-125;goto stop;}
    result=bky_wifi_config_send(io,table,tx,ts,0x80005000,4,&send,&r->completion);if(result)goto stop;
    r->stage=8;
    for(unsigned ms=0;ms<2000;ms++) {
        r->wait_ms=ms;
        result=bky_edma_service(io,&r->completion);if(result)goto stop;
        r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
        r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
        if(r->gerror || r->event_prod){result=-125;goto stop;}
        result=bky_wifi_config_controls(io,table,cb,cs,&cr,r);if(result)goto stop;
        bky_wifi_config_scan(io,pool,r);if(r->version_received)break;
        io->reg.delay_us(io->reg.context,1000);
    }
    result=r->version_received?0:-133;
stop:
    io->reg.write(io->reg.context,0xf8400004,ep);
    io->reg.write(io->reg.context,0xf8000004,rc);
    r->bme_restored=(io->reg.read(io->reg.context,0xf8400004)&0xffff)==ep &&
       (io->reg.read(io->reg.context,0xf8000004)&0xffff)==rc;
    if(!r->bme_restored)return -124;
    io->reg.delay_us(io->reg.context,10000);
    r->tx_rd=io->reg.read(io->reg.context,table+40);r->tx_wr=send.tx_wr;
    r->rx_rd=io->reg.read(io->reg.context,table+8);
    io->sync(io->reg.context,pool,0x100000);r->guard_ok=bky_wifi_config_guard(pool,r);
    if(!r->guard_ok)return -126;
    return result;
}
#endif
