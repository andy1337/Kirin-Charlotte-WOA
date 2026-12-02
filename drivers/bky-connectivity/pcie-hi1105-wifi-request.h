/* SPDX-License-Identifier: GPL-2.0-only
 * Serialized native station-address and ordinary passive-scan requests.
 * Fixed commands only, completion-owned TX reuse, unchanged reserved domain.
 */
#ifndef BKY_PCIE_HI1105_WIFI_REQUEST_H
#define BKY_PCIE_HI1105_WIFI_REQUEST_H
#include "pcie-hi1105-passive-scan.h"
#include "hi1105-station.h"
static int bky_wifi_station_mac_valid(const unsigned char mac[6])
{
    unsigned any=0;for(unsigned n=0;n<6;n++)any|=mac[n];
    return any && !(mac[0]&1);
}
/* mac==NULL requests a new passive scan; otherwise program own native MAC. */
static int bky_wifi_request_prepared_phy(const struct bky_hcc_io *io,unsigned char *pool,
                                  struct bky_wifi_config_result *r,const unsigned char *mac,
                                  const struct bky_wifi_bss *join,unsigned operation,
                                  const unsigned char *own,const struct bky_wifi_key *key,
                                  unsigned scan_band,unsigned scan_append,
                                  const struct bky_wifi_scan_request *prepared,
                                  const struct bky_wifi_phy *phy)
{
    unsigned scan_state=!mac && !join && operation;
    if(scan_state && operation!=5 && operation!=6 && operation!=101 && operation!=103)return -141;
    unsigned shared,host,table,tx,rd,wr,size,rc,ep,page=join || scan_state?13:mac?12:9;
    unsigned char join_packet[512]={0};unsigned join_bytes=0;
    struct bky_hcc_result send={0};int result=-140;
    if(!r->wlan_ready || !r->version_received || !r->guard_ok || !r->bme_restored ||
       (mac && !bky_wifi_station_mac_valid(mac)) || (mac && join) ||
       (!mac && !join && (!r->station_sent || !bky_wifi_station_mac_valid(r->station_address))))return -130;
    /* Validate and serialize while bus mastering is off. No invented peer. */
    if(join) {
        if(!operation || operation>BKY_WIFI_SELECT_CHANNEL)return -141;
        int valid=bky_wifi_station_link_packet_phy(join_packet,r->next_sequence?r->next_sequence:64,
            join,own,operation,&r->link,key,phy);
        if(valid<0)return valid;join_bytes=(unsigned)valid;
        if(operation==BKY_WIFI_AUTH && !r->peer_sent)return -141;
        if(operation==BKY_WIFI_PEER && r->peer_sent)return -141;
    }
    rc=io->reg.read(io->reg.context,0xf8000004)&0xffff;
    ep=io->reg.read(io->reg.context,0xf8400004)&0xffff;
    unsigned command_mode=r->dma_running?6u:2u;
    if((rc&7)!=command_mode || (ep&7)!=command_mode || !bky_wifi_translate(0x400072e4,4,&shared) ||
       !bky_wifi_translate(io->reg.read(io->reg.context,shared),4,&host) ||
       !bky_wifi_translate(io->reg.read(io->reg.context,host),352,&table) ||
       bky_hcc_ring(io,table,1,16,4,&tx,&rd,&wr,&size) || rd!=wr || wr!=r->tx_wr) {
        for(unsigned n=0;n<sizeof(join_packet);n++)((volatile unsigned char *)join_packet)[n]=0;
        return -130;
    }
    send.tx_wr=wr;
    io->reg.write(io->reg.context,0xf8000004,rc|4);
    io->reg.write(io->reg.context,0xf8400004,ep|4);
    if((io->reg.read(io->reg.context,0xf8000004)&7)!=6 ||
       (io->reg.read(io->reg.context,0xf8400004)&7)!=6){result=-132;goto stop;}
    for(unsigned ms=0;ms<100;ms++) {
        result=bky_edma_service(io,&r->completion);if(result)goto stop;
        bky_wifi_config_scan(io,pool,r);
        result=bky_wifi_rx_refill(io,pool,table,r);if(result)goto stop;
        if(!r->completion.tx_pending[page])break;
        io->reg.delay_us(io->reg.context,1000);
    }
    if(r->completion.tx_pending[page]){result=-140;goto stop;}
    if(!r->next_sequence)r->next_sequence=64;
    volatile unsigned char *p=pool+page*4096;
    unsigned bytes;
    if(join) {
        /* Prepared in host scratch; copy into pinned page13 only after its
         * matching native TX completion. Advance sequence only on publish. */
        for(unsigned n=0;n<sizeof(join_packet);n++)p[n]=join_packet[n];
        r->join_prepared=1;
        p[1]=(unsigned char)r->next_sequence++;bytes=join_bytes;
        if(operation==BKY_WIFI_AUTH) {
            r->auth_waiting=1;r->auth_reply=0;r->auth_status=~0u;
            for(unsigned n=0;n<6;n++){r->auth_peer[n]=join->bssid[n];r->auth_own[n]=own[n];}
        }
        if(operation==BKY_WIFI_ASSOC) {
            r->link.assoc_waiting=1;r->link.assoc_reply=0;r->link.assoc_status=~0u;
            r->link.aid=0;r->link.resp_bytes=0;r->link.req_bytes=join_bytes;
            for(unsigned n=0;n<join_bytes;n++)r->link.request[n]=join_packet[64+n];
        }
        if(operation==BKY_WIFI_QUERY_INFO)r->info.pending=1;
    } else if(scan_state) {
        if(operation==101) {
            bky_wifi_start_packet(p);p[1]=(unsigned char)r->next_sequence++;bytes=28;
        } else if(operation==103) {
            /* hd_event_vap.h aliases down to the24-byte start structure.
             * netdev/ifindex are host-only and stay zero, ordinary STA. */
            bky_wifi_station_cfg(p,r->next_sequence++,103,24);bytes=28;
        } else {
            bky_wifi_station_cfg(p,r->next_sequence++,115,1);p[68]=(unsigned char)operation;bytes=5;
        }
        r->join_prepared=1;
    } else if(mac) {
        /* Original mac_cfg_staion_id_param:6-byte address,P2P mode0,pad0. */
        bky_wifi_config_packet(p,2,r->next_sequence++,12,1);
        p[64]=0;p[65]=0;p[66]=8;p[67]=0;
        for(unsigned n=0;n<6;n++)p[68+n]=mac[n];
        r->station_prepared=1;bytes=12;
    } else {
        if(prepared) {
            bky_wifi_config_packet(p,6,r->next_sequence,sizeof(*prepared),1);p[61]=7;
            const unsigned char *source=(const unsigned char *)prepared;
            for(unsigned n=0;n<sizeof(*prepared);n++)p[64+n]=source[n];
        } else if(scan_band==3)bky_wifi_active_5g_packet(p);
        else bky_wifi_band_passive_packet(p,scan_band);
        p[1]=(unsigned char)r->next_sequence++;
        r->scan_cookie++;if(!r->scan_cookie)r->scan_cookie++;
        for(unsigned n=0;n<8;n++)p[64+512+n]=(unsigned char)(r->scan_cookie>>(n*8));
        /* Native BSS|MEAS|STATS: passive RF visit and ordinary channel
         * statistics only. No probe transmission or regulatory changes. */
        p[64+506]=11;r->scan_active_band=scan_band&1;
        r->scan_channel_count=p[64+500];
        for(unsigned n=0;n<r->scan_channel_count;n++)r->scan_channels[n]=p[64+328+4*n];
        /* Original hmac_scan_update_scan_params fills this address even for
         * passive scans. Preserve the native station identity across scans. */
        for(unsigned n=0;n<6;n++)p[64+12+n]=r->station_address[n];
        if(!r->scan_prepared)r->scan_prepared=1; /* Page9 now holds a scan. */
        r->scan_requested=1;r->scan_complete=0;r->scan_status=~0u;r->scan_rounds++;
        if(!scan_append) {
            for(unsigned n=0;n<3;n++)r->scan_raw_bands[n]=r->scan_rejected_bands[n]=0;
            r->scan_other_scope=0;r->bss=(struct bky_wifi_bss_cache){0};
            for(unsigned n=0;n<2;n++)r->scan_chan_mask[n]=r->scan_chan_valid[n]=
                r->scan_chan_time_us[n]=r->scan_chan_rx_us[n]=0;
            r->scan_chan_invalid=0;
        }
        bytes=536;
    }
    io->sync(io->reg.context,(void *)p,64+bytes);
    result=bky_wifi_config_send(io,table,tx,size,0x80000000u+page*4096,bytes,&send,&r->completion);
    if(result)goto stop;
    for(unsigned ms=0;ms<(!mac && !join && !scan_state?6000u:2000u);ms++) {
        r->wait_ms=ms;
        r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
        r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
        if(r->gerror || r->event_prod){result=-125;goto stop;}
        result=bky_edma_service(io,&r->completion);if(result)goto stop;
        bky_wifi_config_scan(io,pool,r);
        result=bky_wifi_rx_refill(io,pool,table,r);if(result)goto stop;
        if((mac || join || scan_state) && !r->completion.tx_pending[page]) {
            if(join && operation==BKY_WIFI_AUTH && !r->auth_reply) {
                io->reg.delay_us(io->reg.context,1000);continue;
            }
            if(join && operation==BKY_WIFI_ASSOC && !r->link.assoc_reply) {
                io->reg.delay_us(io->reg.context,1000);continue;
            }
            if(join) {
                if(operation==BKY_WIFI_AUTH && r->auth_status){result=-142;goto stop;}
                if(operation==BKY_WIFI_ASSOC && (r->link.assoc_status || !r->link.aid || r->link.aid>2007)) {
                    result=-143;goto stop;
                }
                r->station_operations[operation-1]++;
                if(operation==BKY_WIFI_JOIN)r->join_sent++;
                if(operation==BKY_WIFI_PEER)r->peer_sent=1;
                if(operation==BKY_WIFI_ASSOC) {
                    unsigned char ht[40];r->link.associated=1;
                    r->link.ht=bky_wifi_ht20(join,ht) && r->link.resp_bytes>=6 &&
                        bky_wifi_ht20_ies(r->link.response+6,r->link.resp_bytes-6,0,ht);
                    if(phy) {
                        struct bky_wifi_phy accepted;
                        if(r->link.resp_bytes<6 || !bky_wifi_phy_association_offer(join,r->link.response+6,
                            r->link.resp_bytes-6,phy,&accepted)) {
                            accepted=(struct bky_wifi_phy){0};accepted.width_mhz=20;
                            accepted.nss=1;accepted.protocol=bky_wifi_legacy_protocol(join);
                        }
                        r->link.phy=accepted;r->link.phy_active=1;
                        r->link.ht=accepted.protocol==5 || accepted.protocol==6;
                    }
                }
                if(operation==BKY_WIFI_DELETE)r->peer_sent=0;
            } else if(mac) {
                r->station_sent=1;
                for(unsigned n=0;n<6;n++)r->station_address[n]=mac[n];
            }
            result=0;goto stop;
        }
        if(!mac && !join && !scan_state && r->scan_complete){result=r->scan_status?-138:0;if(!result)r->scan_successes++;goto stop;}
        io->reg.delay_us(io->reg.context,1000);
    }
    result=-138;
stop:
    if(result && join && operation==BKY_WIFI_QUERY_INFO)r->info.pending=0;
    if(!mac && !join)r->scan_requested=0;
    r->auth_waiting=r->link.assoc_waiting=0;
    for(unsigned n=0;n<sizeof(join_packet);n++)((volatile unsigned char *)join_packet)[n]=0;
    if(key && !r->completion.tx_pending[page]) {
        volatile unsigned char *sensitive=pool+page*4096;
        for(unsigned n=0;n<512;n++)sensitive[n]=0;
        io->sync(io->reg.context,(void *)sensitive,512);
    }
    io->reg.write(io->reg.context,0xf8400004,ep);io->reg.write(io->reg.context,0xf8000004,rc);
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
static int bky_wifi_request_prepared(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,const unsigned char *mac,const struct bky_wifi_bss *join,
    unsigned operation,const unsigned char *own,const struct bky_wifi_key *key,
    unsigned band,unsigned append,const struct bky_wifi_scan_request *prepared)
{return bky_wifi_request_prepared_phy(io,pool,r,mac,join,operation,own,key,band,append,prepared,0);}
static int bky_wifi_request_core(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,const unsigned char *mac,const struct bky_wifi_bss *join,
    unsigned operation,const unsigned char *own,const struct bky_wifi_key *key,unsigned band,unsigned append)
{return bky_wifi_request_prepared(io,pool,r,mac,join,operation,own,key,band,append,0);}
static int bky_wifi_scan_visit(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,const struct bky_wifi_scan_request *request,unsigned append)
{
    if(!request || !request->channel_count || request->channel_count>2)return -141;
    return bky_wifi_request_prepared(io,pool,r,0,0,0,0,0,request->channels[0].band,append,request);
}
static int bky_wifi_request(const struct bky_hcc_io *io,unsigned char *pool,
                            struct bky_wifi_config_result *r,const unsigned char *mac)
{
    if(mac)return bky_wifi_request_core(io,pool,r,mac,0,0,0,0,0,0);
    /* Original hmac_scan_req_fsm_change_state synchronizes WAIT_SCAN5
     * before dispatch; hmac_scan completion synchronizes SCAN_COMP6.
     * Keep the same completion-owned config page and fixed state ABI. */
    int result=bky_wifi_request_core(io,pool,r,0,0,5,0,0,0,0);
    if(!result)result=bky_wifi_request_core(io,pool,r,0,0,0,0,0,1,0);
    if(!result)result=bky_wifi_request_core(io,pool,r,0,0,0,0,0,0,1);
    if(result)return result;
    unsigned has_5g=0;
    for(unsigned n=0;n<r->bss.count;n++)if(r->bss.entry[n].channel>=36)has_5g=1;
    if(!has_5g)result=bky_wifi_request_core(io,pool,r,0,0,0,0,0,3,1);
    if(!result)result=bky_wifi_request_core(io,pool,r,0,0,6,0,0,0,0);
    return result;
}
static int bky_wifi_join_request(const struct bky_hcc_io *io,unsigned char *pool,
                                 struct bky_wifi_config_result *r,const struct bky_wifi_bss *join)
{return bky_wifi_request_core(io,pool,r,0,join,BKY_WIFI_JOIN,0,0,0,0);}
static int bky_wifi_station_request(const struct bky_hcc_io *io,unsigned char *pool,
                                    struct bky_wifi_config_result *r,const struct bky_wifi_bss *bss,
                                    unsigned operation,const unsigned char *own)
{return bky_wifi_request_core(io,pool,r,0,bss,operation,own,0,0,0);}
static int bky_wifi_key_request(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,const struct bky_wifi_bss *bss,
    const struct bky_wifi_key *key,unsigned remove)
{return bky_wifi_request_core(io,pool,r,0,bss,remove?BKY_WIFI_DEL_KEY:BKY_WIFI_ADD_KEY,r->link.own,key,0,0);}
/* Explicit high-PHY transport entry. Default Windows/control wrappers above
 * retain their existing policy. Association accepts the peer's response and
 * subsequent calls use that accepted profile, including a narrower width. */
static int bky_wifi_station_request_phy(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,const struct bky_wifi_bss *bss,unsigned operation,
    const unsigned char *own,const struct bky_wifi_phy *offered)
{
    if(!offered)return -141;
    const struct bky_wifi_phy *phy=r->link.associated && r->link.phy_active?&r->link.phy:offered;
    return bky_wifi_request_prepared_phy(io,pool,r,0,bss,operation,own,0,0,0,0,phy);
}
static int bky_wifi_station_sync_channel_phy(const struct bky_hcc_io *io,unsigned char *pool,
    struct bky_wifi_config_result *r,const struct bky_wifi_bss *bss,const unsigned char *own)
{
    if(!r->link.associated || !r->link.phy_active)return -141;
    int result=bky_wifi_station_request_phy(io,pool,r,bss,BKY_WIFI_CLEAR_CHANNEL_CAL,own,&r->link.phy);
    if(!result)result=bky_wifi_station_request_phy(io,pool,r,bss,BKY_WIFI_SELECT_CHANNEL,own,&r->link.phy);
    return result;
}
#endif
