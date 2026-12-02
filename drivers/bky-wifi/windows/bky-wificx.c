/* SPDX-License-Identifier: GPL-2.0-only
 * Native Hi1105 WiFiCx station control frontend. The radio is real and scan
 * results and association replies come solely from native firmware.
 * Only report a link after actual authentication and association succeed.
 */
#include <ntddk.h>
#include <wdf.h>
#include <netadaptercx.h>
#include <wificx.h>
#include "bky-wificx.h"
#include "../../bky-connectivity/wificx-link-tlv.h"
#include "../../bky-connectivity/wificx-scan-plan.h"
#include "../../bky-connectivity/wificx-receive-policy.h"
#include "../../bky-connectivity/wificx-phy-rates.h"
#include <net/virtualaddress.h>
C_ASSERT(WDI_TLV_PHY_TYPE_LIST==0x19);
#define LOG(...) DbgPrintEx(DPFLTR_IHVDRIVER_ID,DPFLTR_ERROR_LEVEL,"BKYWIFICX: " __VA_ARGS__)
typedef struct {
    WIFIREQUEST Request;WDI_MESSAGE_HEADER Header;UINT16 Id;BOOLEAN Cancelled;
} BKY_CX_COMMAND;
typedef struct {
    WDFDEVICE Device;NETADAPTER Adapter;WDFWORKITEM Work,DataWork;WDFSPINLOCK Lock;
    WDFWAITLOCK Hardware;WDFTIMER DataTimer;volatile LONG DataQueued,Stopping;
    NETPACKETQUEUE Tx,Rx;unsigned TxActive,RxActive,TxState,TxCount;
    unsigned TxPacket[BKY_WIFI_TX_BATCH],TxFragmentEnd[BKY_WIFI_TX_BATCH];
    NTSTATUS TxStatus;unsigned RxHead,RxTail,DataDrops;
    struct bky_wifi_tx_frame TxData[BKY_WIFI_TX_BATCH],TxStage[BKY_WIFI_TX_BATCH];
    struct bky_wifi_ethernet RxData[128],RxStage[128];
    BKY_CX_COMMAND Queue[16];unsigned Head,Tail,Active,IndicationsReady,LinkLost;
    struct bky_wifi_receive_policy Receive;
    WDI_MESSAGE_HEADER CurrentHeader;UINT16 CurrentId;BOOLEAN CurrentActive;
    unsigned LinkGeneration,TxGeneration;
    unsigned LinkInfoRevision;
    ULONGLONG NextLinkQuery,LinkQueryDeadline;
    volatile LONG CancelCommand;
    UINT32 ConnectionQuality;
    unsigned char Mac[6],TxPeer[6];
    WIFI_PHY_INFO Phy[5];WDI_PHY_TYPE PhyType[5],BandPhy[2][3];WIFI_BAND_INFO Band[2];
    WDI_CHANNEL_MAPPING_ENTRY Channels[26];
    DOT11_AUTH_CIPHER_PAIR Algorithm[2];
    struct bky_wifi_bss Candidate;struct bky_wifi_profile Profile;
    struct {unsigned Index;struct bky_wifi_profile Profile;} Candidates[BKY_WIFI_BSS_MAX];
    unsigned CandidateCount;
    WDI_MESSAGE_HEADER LinkHeader;
} BKY_WIFI_CX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(BKY_WIFI_CX,Cx)
typedef struct {BKY_WIFI_CX *Owner;} BKY_CX_ADAPTER;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(BKY_CX_ADAPTER,CxAdapter)
typedef struct {const NET_RING_COLLECTION *Rings;BOOLEAN Receive;BKY_WIFI_CX *Owner;NET_EXTENSION Address;} BKY_CX_QUEUE;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(BKY_CX_QUEUE,CxQueue)
EVT_WIFI_DEVICE_SEND_COMMAND SendCommand;
EVT_WIFI_DEVICE_CREATE_ADAPTER CreateAdapter;
EVT_WIFI_DEVICE_CREATE_WIFIDIRECTDEVICE CreateDirect;
EVT_WDF_WORKITEM CommandWork;
EVT_NET_ADAPTER_CREATE_TXQUEUE CreateTx;
EVT_NET_ADAPTER_CREATE_RXQUEUE CreateRx;
EVT_PACKET_QUEUE_ADVANCE Advance;
EVT_PACKET_QUEUE_CANCEL Cancel;
EVT_PACKET_QUEUE_SET_NOTIFICATION_ENABLED Notification;
static NTSTATUS Indicate(BKY_WIFI_CX *c,UINT16 id,const WDI_MESSAGE_HEADER *request,
                          NTSTATUS result,BOOLEAN bss)
{
    const struct bky_wifi_bss_cache *cache=BkyWifiNativeBss(c->Device);
    unsigned bytes=sizeof(WDI_MESSAGE_HEADER);
    if(bss)for(unsigned n=0;n<cache->count;n++)bytes+=54+cache->entry[n].ie_bytes;
    WDF_OBJECT_ATTRIBUTES attributes;WDF_OBJECT_ATTRIBUTES_INIT(&attributes);attributes.ParentObject=c->Device;
    WDFMEMORY memory;unsigned char *data;
    NTSTATUS status=WdfMemoryCreate(&attributes,NonPagedPoolNx,'iWKB',bytes,&memory,(PVOID *)&data);
    if(!NT_SUCCESS(status))return status;
    RtlZeroMemory(data,bytes);WDI_MESSAGE_HEADER *header=(void *)data;
    *header=*request;header->Status=(NDIS_STATUS)result;
    if(bss) {
        header->TransactionId=0;unsigned at=sizeof(*header);
        unsigned own_lab_present=0;
        static const unsigned char own_lab_name[]="BKY-WOA-LAB";
        for(unsigned n=0;n<cache->count;n++) {
            if(cache->entry[n].ssid_bytes==sizeof(own_lab_name)-1 &&
               RtlCompareMemory(cache->entry[n].ssid,own_lab_name,sizeof(own_lab_name)-1)==sizeof(own_lab_name)-1)
                own_lab_present=1;
            unsigned size=bky_wifi_bss_tlv(&cache->entry[n],data+at,bytes-at);
            if(!size){WdfObjectDelete(memory);return STATUS_DATA_ERROR;}at+=size;
        }
        LOG("known own-lab test SSID present=%u; no peer identifiers logged\n",own_lab_present);
    }
    WifiDeviceReceiveIndication(c->Device,id,memory);
    LOG("indication id=%u transaction=%u bytes=%u status=%08x BSS=%u\n",
        id,header->TransactionId,bytes,result,bss?cache->count:0);
    /* The target's original WifiCx ReceiveIndication copies all bytes into
     * its own allocated notification before returning (RVA31a0..3360,
     * copy at3340). Release our allocation after that synchronous call.
     * Keeping every indication until teardown imposed a 128-message limit. */
    WdfObjectDelete(memory);
    return STATUS_SUCCESS;
}
static const unsigned char *FindTlv(const unsigned char *p,unsigned bytes,unsigned type,unsigned *length)
{
    for(unsigned at=0;at<bytes;) {
        if(bytes-at<4)return NULL;
        unsigned tag=bky_bss_le16(p+at),size=bky_bss_le16(p+at+2);
        if(size>bytes-at-4)return NULL;
        if(tag==type){*length=size;return p+at+4;}at+=size+4;
    }
    return NULL;
}
static BOOLEAN AlgorithmPresent(const unsigned char *p,unsigned bytes,unsigned tag,unsigned wanted)
{
    unsigned size=0;const unsigned char *list=FindTlv(p,bytes,tag,&size);
    if(!list || !size || size%4)return FALSE;
    for(unsigned at=0;at<size;at+=4)if(bky_bss_le32(list+at)==wanted)return TRUE;
    return FALSE;
}
static BOOLEAN MacInList(const unsigned char *list,unsigned bytes,const unsigned char mac[6])
{
    for(unsigned at=0;at<bytes;at+=6) {
        unsigned same=1,wildcard=1;
        for(unsigned n=0;n<6;n++){if(list[at+n]!=mac[n])same=0;if(list[at+n]!=255)wildcard=0;}
        if(same || wildcard)return TRUE;
    }
    return FALSE;
}
static const struct bky_wifi_bss *SelectedBss(BKY_WIFI_CX *c,const unsigned char *payload,unsigned bytes,BOOLEAN roam)
{
    c->CandidateCount=0;
    unsigned char previous_ssid[32];unsigned previous_ssid_bytes=c->Candidate.ssid_bytes;
    struct bky_wifi_profile previous_profile=c->Profile;
    if(roam) {
        if(!previous_ssid_bytes || previous_ssid_bytes>32)return NULL;
        for(unsigned n=0;n<previous_ssid_bytes;n++)previous_ssid[n]=c->Candidate.ssid[n];
    }
    unsigned length=0;const unsigned char *parameters=FindTlv(payload,bytes,WDI_TLV_CONNECT_PARAMETERS,&length);
    if(!parameters)return NULL;
    unsigned ssid_bytes=0,settings_bytes=0,size=0;
    const unsigned char *ssid=FindTlv(parameters,length,WDI_TLV_SSID,&ssid_bytes);
    const unsigned char *settings=FindTlv(parameters,length,WDI_TLV_CONNECTION_SETTINGS,&settings_bytes);
    if(!ssid || !ssid_bytes || ssid_bytes>32 || !settings || settings_bytes<5 ||
       settings[0]!=(unsigned)roam || settings[3] || settings[4])return NULL;
    if(roam && (ssid_bytes!=previous_ssid_bytes || RtlCompareMemory(ssid,previous_ssid,ssid_bytes)!=ssid_bytes))return NULL;
    if(settings_bytes>=14 && settings[13])return NULL; /* 11v not advertised yet. */
    unsigned allowed_bytes=0,denied_bytes=0,extra_bytes=0;
    const unsigned char *allowed=FindTlv(parameters,length,WDI_TLV_ALLOWED_BSSIDS_LIST,&allowed_bytes);
    const unsigned char *denied=FindTlv(parameters,length,WDI_TLV_DISALLOWED_BSSIDS_LIST,&denied_bytes);
    if(allowed_bytes%6 || denied_bytes%6)return NULL;
    if(FindTlv(parameters,length,WDI_TLV_EXTRA_ASSOCIATION_REQUEST_IES,&extra_bytes) && extra_bytes)return NULL;
    const struct bky_wifi_bss_cache *cache=BkyWifiNativeBss(c->Device);
    for(unsigned at=0;at+4<=bytes;) {
        unsigned tag=bky_bss_le16(payload+at),candidate_bytes=bky_bss_le16(payload+at+2);
        if(candidate_bytes>bytes-at-4)return NULL;
        const unsigned char *candidate=payload+at+4;at+=candidate_bytes+4;
        if(tag!=WDI_TLV_CONNECT_BSS_ENTRY)continue;
        const unsigned char *bssid=FindTlv(candidate,candidate_bytes,WDI_TLV_BSSID,&size);
        if(!bssid || size!=6)continue;
        if((allowed_bytes && !MacInList(allowed,allowed_bytes,bssid)) ||
           (denied_bytes && MacInList(denied,denied_bytes,bssid)))continue;
        if((FindTlv(candidate,candidate_bytes,WDI_TLV_EXTRA_ASSOCIATION_REQUEST_IES,&extra_bytes) && extra_bytes) ||
           (FindTlv(candidate,candidate_bytes,WDI_TLV_PMKID,&extra_bytes) && extra_bytes) ||
           (FindTlv(candidate,candidate_bytes,WDI_TLV_FT_INITIAL_ASSOC_PARAMETERS,&extra_bytes) && extra_bytes) ||
           (FindTlv(candidate,candidate_bytes,WDI_TLV_FT_REASSOC_PARAMETERS,&extra_bytes) && extra_bytes))continue;
        for(unsigned n=0;n<cache->count;n++) {
            const struct bky_wifi_bss *b=&cache->entry[n];
            if(b->ssid_bytes!=ssid_bytes || RtlCompareMemory(b->ssid,ssid,ssid_bytes)!=ssid_bytes ||
               RtlCompareMemory(b->bssid,bssid,6)!=6)continue;
            struct bky_wifi_profile profile={b->rsn?7u:1u,b->rsn?4u:0u};
            if(roam && (profile.auth!=previous_profile.auth || profile.cipher!=previous_profile.cipher))continue;
            if(settings[2] && !profile.cipher)continue;
            if(!bky_wifi_profile_matches(b,&profile) ||
               !AlgorithmPresent(parameters,length,WDI_TLV_AUTH_ALGO_LIST,profile.auth) ||
               !AlgorithmPresent(parameters,length,WDI_TLV_UNICAST_CIPHER_ALGO_LIST,profile.cipher) ||
               !AlgorithmPresent(parameters,length,WDI_TLV_MULTICAST_CIPHER_ALGO_LIST,profile.cipher))continue;
            unsigned duplicate=0;
            for(unsigned k=0;k<c->CandidateCount;k++)if(c->Candidates[k].Index==n)duplicate=1;
            if(!duplicate && c->CandidateCount<BKY_WIFI_BSS_MAX) {
                unsigned k=c->CandidateCount++;c->Candidates[k].Index=n;c->Candidates[k].Profile=profile;
            }
        }
    }
    return c->CandidateCount?&cache->entry[c->Candidates[0].Index]:NULL;
}
/* Called with Hardware held. Poll measurements never change connection
 * generation or recycle queues. Initial state uses the negotiated ceiling;
 * later indications require a real, completed native response. */
static void LinkMetrics(BKY_WIFI_CX *c,BOOLEAN initial)
{
    if(!c->Adapter)return;
    const struct bky_wifi_station_info *info=BkyWifiNativeInfo(c->Device);
    if(!initial && (!info->valid || !info->rssi_valid || !info->rate_valid || info->revision==c->LinkInfoRevision))return;
    unsigned negotiated_kbps=bky_wifi_link_rate_kbps(BkyWifiNativeLink(c->Device));
    unsigned tx=initial?negotiated_kbps:info->tx_kbps,rx=initial?negotiated_kbps:info->rx_kbps;
    int rssi=initial?c->Candidate.rssi:info->rssi;
    NET_ADAPTER_LINK_STATE state;NET_ADAPTER_LINK_STATE_INIT(&state,(ULONG64)tx*1000,MediaConnectStateConnected,
        MediaDuplexStateHalf,NetAdapterPauseFunctionTypeUnsupported,NetAdapterAutoNegotiationFlagNone);
    state.RxLinkSpeed=(ULONG64)rx*1000;
    NetAdapterSetLinkState(c->Adapter,&state);
    /* WiFiCx delivers SendCommand after WifiDeviceInitialize. Its station
     * path need not send the old WDI ready-to-receive task (18). */
    {
        unsigned char payload[63];
        unsigned width=initial?BkyWifiNativeLink(c->Device)->phy_active?BkyWifiNativeLink(c->Device)->phy.width_mhz:20:info->width_mhz;
        unsigned tx_mcs=initial || !info->tx_mcs_valid?BKY_WIFI_MCS_UNAVAILABLE:info->tx_mcs;
        unsigned rx_mcs=BKY_WIFI_MCS_UNAVAILABLE;
        unsigned bytes=bky_wifi_link_state_tlv(payload,sizeof(payload),c->Mac,c->Candidate.bssid,
            c->Candidate.channel,tx,rx,rssi,width,tx_mcs,rx_mcs);
        if(bytes) {
            WDF_OBJECT_ATTRIBUTES a;WDF_OBJECT_ATTRIBUTES_INIT(&a);a.ParentObject=c->Device;
            WDFMEMORY memory;unsigned char *data;
            NTSTATUS status=WdfMemoryCreate(&a,NonPagedPoolNx,'qWKB',sizeof(WDI_MESSAGE_HEADER)+bytes,
                &memory,(PVOID *)&data);
            if(NT_SUCCESS(status)) {
                WDI_MESSAGE_HEADER *header=(void *)data;*header=c->LinkHeader;
                header->TransactionId=0;header->Status=STATUS_SUCCESS;
                RtlCopyMemory(data+sizeof(*header),payload,bytes);
                WifiDeviceReceiveIndication(c->Device,WDI_INDICATION_LINK_STATE_CHANGE,memory);
                WdfObjectDelete(memory);
                if(!initial)c->LinkInfoRevision=info->revision;
                LOG("link quality RSSI=%d dBm quality=%u channel=%u tx-kbps=%u rx-kbps=%u native-sample=%u negotiated-limit-kbps=%u\n",
                    rssi,bky_wifi_link_quality(rssi),c->Candidate.channel,tx,rx,!initial,negotiated_kbps);
            } else LOG("link quality indication allocation failed=%08x\n",status);
        } else LOG("link quality unavailable RSSI=%d dBm\n",rssi);
    }
}
static void LinkState(BKY_WIFI_CX *c,BOOLEAN connected)
{
    if(!c->Adapter)return;
    WdfSpinLockAcquire(c->Lock);c->LinkGeneration++;
    if(!connected)c->RxHead=c->RxTail;
    for(unsigned n=0;n<6;n++)c->TxPeer[n]=connected?BkyWifiNativeLink(c->Device)->peer[n]:0;
    WdfSpinLockRelease(c->Lock);
    c->LinkInfoRevision=0;c->NextLinkQuery=KeQueryInterruptTime()+10000000;c->LinkQueryDeadline=0;
    if(connected)LinkMetrics(c,TRUE);
    else {
        NET_ADAPTER_LINK_STATE state;NET_ADAPTER_LINK_STATE_INIT_DISCONNECTED(&state);
        NetAdapterSetLinkState(c->Adapter,&state);
    }
}
static void PollLinkInfo(BKY_WIFI_CX *c)
{
    if(c->Stopping || !BkyWifiNativeReady(c->Device) || !BkyWifiNativeLink(c->Device)->authorized)return;
    ULONGLONG now=KeQueryInterruptTime();
    const struct bky_wifi_station_info *info=BkyWifiNativeInfo(c->Device);
    if(info->pending && c->LinkQueryDeadline && now>=c->LinkQueryDeadline)
        BkyWifiNativeQueryInfo(c->Device,TRUE);
    LinkMetrics(c,FALSE);
    if(now>=c->NextLinkQuery && !info->pending) {
        c->NextLinkQuery=now+50000000;c->LinkQueryDeadline=now+10000000;
        NTSTATUS status=BkyWifiNativeQueryInfo(c->Device,FALSE);
        if(!NT_SUCCESS(status))LOG("native link-info query status=%08x\n",status);
        LinkMetrics(c,FALSE);
    }
}
static NTSTATUS ParseConnectionQuality(const unsigned char *payload,unsigned bytes,UINT32 *quality)
{
    unsigned found=0;UINT32 value=0;
    for(unsigned at=0;at<bytes;) {
        if(bytes-at<4)return STATUS_INVALID_PARAMETER;
        unsigned tag=bky_bss_le16(payload+at),size=bky_bss_le16(payload+at+2);
        if(size>bytes-at-4)return STATUS_INVALID_PARAMETER;
        if(tag==WDI_TLV_CONNECTION_QUALITY_PARAMETERS) {
            if(++found!=1 || size!=4)return STATUS_INVALID_PARAMETER;
            value=bky_bss_le32(payload+at+4);
            if(value<WDI_CONNECTION_QUALITY_AUTO_POWER_SAVE ||
               value>WDI_CONNECTION_QUALITY_NO_POWER_SAVE)return STATUS_INVALID_PARAMETER;
        } else if(tag==WDI_TLV_LOW_LATENCY_CONNECTION_QUALITY_PARAMETERS) {
            if(size!=2)return STATUS_INVALID_PARAMETER;
        } else return STATUS_NOT_SUPPORTED;
        at+=size+4;
    }
    if(found!=1)return STATUS_INVALID_PARAMETER;
    *quality=value;return STATUS_SUCCESS;
}
static void Disassociation(BKY_WIFI_CX *c)
{
    WDF_OBJECT_ATTRIBUTES a;WDF_OBJECT_ATTRIBUTES_INIT(&a);a.ParentObject=c->Device;
    WDFMEMORY memory;unsigned char *data;
    if(!NT_SUCCESS(WdfMemoryCreate(&a,NonPagedPoolNx,'dWKB',sizeof(WDI_MESSAGE_HEADER)+14,&memory,(PVOID *)&data)))return;
    *(WDI_MESSAGE_HEADER *)data=c->LinkHeader;((WDI_MESSAGE_HEADER *)data)->TransactionId=0;
    ((WDI_MESSAGE_HEADER *)data)->Status=STATUS_SUCCESS;
    const struct bky_wifi_link *link=BkyWifiNativeLink(c->Device);unsigned char *p=data+sizeof(WDI_MESSAGE_HEADER);
    bky_tlv_u16(p,0xbc);bky_tlv_u16(p+2,10);RtlCopyMemory(p+4,link->peer,6);
    bky_tlv_u32(p+10,link->disconnected?WDI_ASSOC_STATUS_PEER_DISASSOCIATED:WDI_ASSOC_STATUS_DISASSOCIATED_BY_HOST);
    WifiDeviceReceiveIndication(c->Device,WDI_INDICATION_DISASSOCIATION,memory);WdfObjectDelete(memory);
}
static NTSTATUS AssociationResult(BKY_WIFI_CX *c,const WDI_MESSAGE_HEADER *request,NTSTATUS result)
{
    const struct bky_wifi_link *link=BkyWifiNativeLink(c->Device);unsigned status=0;
    if(!NT_SUCCESS(result)) {
        status=1;
        if(link->stage==BKY_WIFI_AUTH)status=link->auth_bytes?44:41;
        if(link->stage==BKY_WIFI_ASSOC)status=link->assoc_reply?54:51;
    }
    WDF_OBJECT_ATTRIBUTES a;WDF_OBJECT_ATTRIBUTES_INIT(&a);a.ParentObject=c->Device;
    WDFMEMORY memory;unsigned char *data;
    NTSTATUS s=WdfMemoryCreate(&a,NonPagedPoolNx,'aWKB',sizeof(WDI_MESSAGE_HEADER)+4096,&memory,(PVOID *)&data);
    if(!NT_SUCCESS(s))return s;
    *(WDI_MESSAGE_HEADER *)data=*request;((WDI_MESSAGE_HEADER *)data)->TransactionId=0;
    ((WDI_MESSAGE_HEADER *)data)->Status=STATUS_SUCCESS;
    unsigned bytes=bky_wifi_assoc_result_tlv(data+sizeof(WDI_MESSAGE_HEADER),4096,link,status,
        c->Candidate.channel>14?WDI_BAND_ID_5000:WDI_BAND_ID_2400,
        link->phy_active && link->phy.protocol==6?WDI_PHY_TYPE_VHT:
        link->ht?WDI_PHY_TYPE_HT:c->Candidate.channel>14?WDI_PHY_TYPE_OFDM:WDI_PHY_TYPE_ERP,&c->Candidate);
    if(!bytes){WdfObjectDelete(memory);return STATUS_DATA_ERROR;}
    /* WDFMEMORY size must match TLV bytes; do not expose uninitialized tail. */
    WDFMEMORY exact;unsigned char *copy;
    s=WdfMemoryCreate(&a,NonPagedPoolNx,'aWKB',sizeof(WDI_MESSAGE_HEADER)+bytes,&exact,(PVOID *)&copy);
    if(NT_SUCCESS(s)) {
        RtlCopyMemory(copy,data,sizeof(WDI_MESSAGE_HEADER)+bytes);
        WifiDeviceReceiveIndication(c->Device,WDI_INDICATION_ASSOCIATION_RESULT,exact);WdfObjectDelete(exact);
    }
    WdfObjectDelete(memory);LOG("association result=%u actual-status=%08x req=%u response=%u\n",status,result,link->req_bytes,link->resp_bytes);
    return s;
}
static NTSTATUS ParseKey(BKY_WIFI_CX *c,const unsigned char *p,unsigned bytes,struct bky_wifi_key *key,BOOLEAN remove)
{
    unsigned size=0;RtlZeroMemory(key,sizeof(*key));
    const unsigned char *type=FindTlv(p,bytes,WDI_TLV_CIPHER_KEY_TYPE_INFO,&size);
    if(!type || size!=13 || bky_bss_le32(type)!=4 || type[8])return STATUS_NOT_SUPPORTED;
    unsigned direction=bky_bss_le32(type+4),kind=bky_bss_le32(type+9);
    if((kind!=1 && kind!=2) || (kind==1 && direction!=3) || (kind==2 && direction!=1 && direction!=3))return STATUS_NOT_SUPPORTED;
    key->pairwise=kind==1;
    const unsigned char *peer=FindTlv(p,bytes,WDI_TLV_PEER_MAC_ADDRESS,&size);
    if(peer && (size!=6 || RtlCompareMemory(peer,BkyWifiNativeLink(c->Device)->peer,6)!=6))return STATUS_INVALID_PARAMETER;
    if(key->pairwise && !peer)return STATUS_INVALID_PARAMETER;
    const unsigned char *index=FindTlv(p,bytes,WDI_TLV_CIPHER_KEY_ID,&size);
    if(index){if(size!=4)return STATUS_INVALID_PARAMETER;key->index=bky_bss_le32(index);}
    else if(!key->pairwise)return STATUS_INVALID_PARAMETER;
    if(key->index>3)return STATUS_INVALID_PARAMETER;
    if(remove)return STATUS_SUCCESS;
    const unsigned char *material=FindTlv(p,bytes,WDI_TLV_CIPHER_KEY_CCMP_KEY,&size);
    if(!material || size!=16)return STATUS_INVALID_PARAMETER;RtlCopyMemory(key->material,material,16);
    const unsigned char *sequence=FindTlv(p,bytes,WDI_TLV_CIPHER_KEY_RECEIVE_SEQUENCE_COUNT,&size);
    if(sequence){if(size!=6)return STATUS_INVALID_PARAMETER;key->sequence_bytes=6;RtlCopyMemory(key->sequence,sequence,6);}
    return STATUS_SUCCESS;
}
static NTSTATUS CipherKeys(BKY_WIFI_CX *c,const unsigned char *payload,unsigned bytes,BOOLEAN remove)
{
    /* Validate the entire request before programming any key; never log TLV
     * contents or retain a Windows-provided key in the command context. */
    for(unsigned pass=0;pass<2;pass++) {
        unsigned count=0;
        for(unsigned at=0;at<bytes;) {
            if(bytes-at<4)return STATUS_INVALID_PARAMETER;
            unsigned tag=bky_bss_le16(payload+at),size=bky_bss_le16(payload+at+2);
            if(size>bytes-at-4 || tag!=(remove?WDI_TLV_DELETE_CIPHER_KEY_INFO:WDI_TLV_SET_CIPHER_KEY_INFO) || ++count>8)return STATUS_INVALID_PARAMETER;
            struct bky_wifi_key key;NTSTATUS result=ParseKey(c,payload+at+4,size,&key,remove);
            if(NT_SUCCESS(result) && pass)result=BkyWifiNativeKey(c->Device,&key,remove);
            RtlSecureZeroMemory(&key,sizeof(key));if(!NT_SUCCESS(result))return result;
            at+=size+4;
        }
        if(!count)return STATUS_INVALID_PARAMETER;
    }
    return STATUS_SUCCESS;
}
static NTSTATUS PrivacyExemptions(const unsigned char *p,unsigned bytes)
{
    for(unsigned at=0;at<bytes;at+=14) {
        if(bytes-at<14 || bky_bss_le16(p+at)!=WDI_TLV_PRIVACY_EXEMPTION_ENTRY ||
           bky_bss_le16(p+at+2)!=10)return STATUS_INVALID_PARAMETER;
        /* WDI specifies EtherType in network byte order. */
        if(p[at+4]!=0x88 || p[at+5]!=0x8e || bky_bss_le32(p+at+6)!=1 ||
           bky_bss_le32(p+at+10)!=3)return STATUS_NOT_SUPPORTED;
    }
    return STATUS_SUCCESS;
}
static NTSTATUS MulticastList(BKY_WIFI_CX *c,const unsigned char *p,unsigned bytes)
{
    unsigned count=0,size=0;const unsigned char *addresses=FindTlv(p,bytes,WDI_TLV_MULTICAST_LIST,&size);
    if(bytes && (!addresses || bytes!=size+4))return STATUS_INVALID_PARAMETER;
    if(size%6 || size/6>BKY_WIFI_MULTICAST_MAX)return STATUS_INVALID_PARAMETER;
    count=size/6;
    for(unsigned n=0;n<count;n++) {
        if(!(addresses[n*6]&1))return STATUS_INVALID_PARAMETER;
        unsigned broadcast=1;for(unsigned k=0;k<6;k++)if(addresses[n*6+k]!=0xff)broadcast=0;
        if(broadcast)return STATUS_INVALID_PARAMETER;
    }
    WdfSpinLockAcquire(c->Lock);c->Receive.count=count;
    RtlZeroMemory(c->Receive.multicast,sizeof(c->Receive.multicast));
    if(size)RtlCopyMemory(c->Receive.multicast,addresses,size);
    WdfSpinLockRelease(c->Lock);return STATUS_SUCCESS;
}
static NTSTATUS RadioStatus(BKY_WIFI_CX *c,const WDI_MESSAGE_HEADER *request,BOOLEAN enabled)
{
    WDF_OBJECT_ATTRIBUTES a;WDF_OBJECT_ATTRIBUTES_INIT(&a);a.ParentObject=c->Device;
    WDFMEMORY memory;unsigned char *data;
    NTSTATUS result=WdfMemoryCreate(&a,NonPagedPoolNx,'rWKB',sizeof(*request)+6,&memory,(PVOID *)&data);
    if(!NT_SUCCESS(result))return result;
    WDI_MESSAGE_HEADER *header=(void *)data;*header=*request;header->TransactionId=0;header->Status=STATUS_SUCCESS;
    unsigned char *p=data+sizeof(*request);bky_tlv_u16(p,WDI_TLV_RADIO_STATE);bky_tlv_u16(p+2,2);p[4]=1;p[5]=!!enabled;
    WifiDeviceReceiveIndication(c->Device,WDI_INDICATION_RADIO_STATUS,memory);WdfObjectDelete(memory);return STATUS_SUCCESS;
}
static NTSTATUS ScanTask(BKY_WIFI_CX *c,const WDI_MESSAGE_HEADER *header,const struct bky_wifi_scan_plan *plan)
{
    ULONGLONG start=KeQueryInterruptTime(),last_report=start;
    unsigned append=0,repeat=0,last_count=0,visits=0;
    NTSTATUS result=STATUS_SUCCESS;
    do {
        ULONGLONG cycle_start=KeQueryInterruptTime();
        unsigned cursor=0,cycle_visits=0;
        append=0;last_count=0;
        while(cursor<BKY_WIFI_CHANNEL_COUNT) {
            if(c->Stopping || InterlockedCompareExchange(&c->CancelCommand,0,0))return STATUS_CANCELLED;
            WdfWaitLockAcquire(c->Hardware,NULL);
            struct bky_wifi_scan_request request;
            unsigned next=bky_wifi_scan_plan_request(plan,cursor,BkyWifiNativeLink(c->Device)->associated,&request);
            if(!request.channel_count){WdfWaitLockRelease(c->Hardware);break;}
            ULONGLONG now=KeQueryInterruptTime();
            unsigned cost=request.channel_count*request.dwell_ms+(request.return_home?request.home_ms:0);
            if((now-cycle_start)/10000+cost>plan->maximum_ms){WdfWaitLockRelease(c->Hardware);break;}
            if(c->Stopping || InterlockedCompareExchange(&c->CancelCommand,0,0))result=STATUS_CANCELLED;
            else result=BkyWifiNativeScanVisit(c->Device,&request,(BOOLEAN)append);
            if(NT_SUCCESS(result)) {
                append=1;visits++;cycle_visits++;
                const struct bky_wifi_bss_cache *cache=BkyWifiNativeBss(c->Device);
                now=KeQueryInterruptTime();
                if(plan->live && (cache->count>=last_count+3 || now-last_report>=5000000)) {
                    result=Indicate(c,WDI_INDICATION_BSS_ENTRY_LIST,header,STATUS_SUCCESS,TRUE);
                    last_count=cache->count;last_report=now;
                }
            }
            WdfWaitLockRelease(c->Hardware);
            if(!NT_SUCCESS(result))return result;
            cursor=next;
            /* Let ordinary TX/RX work run between bounded channel visits. */
            LARGE_INTEGER delay;delay.QuadPart=-10000;KeDelayExecutionThread(KernelMode,FALSE,&delay);
        }
        if(!cycle_visits)return STATUS_IO_TIMEOUT;
        repeat++;
    } while(!plan->repeat || repeat<plan->repeat);
    WdfWaitLockAcquire(c->Hardware,NULL);
    if(c->Stopping || InterlockedCompareExchange(&c->CancelCommand,0,0))result=STATUS_CANCELLED;
    else if(append)result=Indicate(c,WDI_INDICATION_BSS_ENTRY_LIST,header,STATUS_SUCCESS,TRUE);
    LOG("planned scan result=%08x visits=%u repeats=%u cache=%u elapsed-ms=%I64u\n",
        result,visits,repeat,append?BkyWifiNativeBss(c->Device)->count:0,(KeQueryInterruptTime()-start)/10000);
    WdfWaitLockRelease(c->Hardware);return result;
}
/* Hardware held throughout. Ordinary host-directed roaming uses a fresh
 * authentication/association, not FT or a reassociation-frame claim. Keep
 * the old header/peer until the disassociation indication has been sent. */
static NTSTATUS ConnectTask(BKY_WIFI_CX *c,const WDI_MESSAGE_HEADER *header,BOOLEAN roam)
{
    if(c->Stopping || InterlockedCompareExchange(&c->CancelCommand,0,0))return STATUS_CANCELLED;
    if(!c->CandidateCount)return STATUS_NOT_FOUND;
    const struct bky_wifi_bss_cache *preferred=BkyWifiNativeBss(c->Device);
    if(c->Candidates[0].Index>=preferred->count)return STATUS_NOT_FOUND;
    const struct bky_wifi_link *old=BkyWifiNativeLink(c->Device);
    if(roam && old->associated && RtlCompareMemory(old->peer,preferred->entry[c->Candidates[0].Index].bssid,6)==6)return STATUS_SUCCESS;
    if(old->associated) {
        NTSTATUS disconnected=BkyWifiNativeDisconnect(c->Device);
        if(!NT_SUCCESS(disconnected))return disconnected;
        LinkState(c,FALSE);Disassociation(c);
    }
    c->LinkHeader=*header;c->LinkLost=0;LinkState(c,FALSE);
    NTSTATUS result=STATUS_NOT_FOUND;
    for(unsigned attempt=0;attempt<c->CandidateCount;attempt++) {
        if(c->Stopping || InterlockedCompareExchange(&c->CancelCommand,0,0)){result=STATUS_CANCELLED;break;}
        const struct bky_wifi_bss_cache *cache=BkyWifiNativeBss(c->Device);
        unsigned index=c->Candidates[attempt].Index;
        if(index>=cache->count){result=STATUS_NOT_FOUND;break;}
        c->Candidate=cache->entry[index];c->Profile=c->Candidates[attempt].Profile;
        result=BkyWifiNativeJoin(c->Device,&c->Candidate,&c->Profile,&c->CancelCommand);
        if(result==STATUS_CANCELLED)break;
        NTSTATUS indicated=AssociationResult(c,header,result);
        LOG("connection candidate=%u/%u roam=%u native=%08x notification=%08x\n",attempt+1,c->CandidateCount,roam,result,indicated);
        if(!NT_SUCCESS(indicated)){BkyWifiNativeDisconnect(c->Device);result=indicated;break;}
        if(NT_SUCCESS(result) || !BkyWifiNativeReady(c->Device))break;
    }
    if(!NT_SUCCESS(result) && BkyWifiNativeReady(c->Device))BkyWifiNativeDisconnect(c->Device);
    if(NT_SUCCESS(result)) {
        BOOLEAN power_save=(c->ConnectionQuality==WDI_CONNECTION_QUALITY_AUTO_POWER_SAVE);
        NTSTATUS ps=BkyWifiNativeSetPowerSave(c->Device,power_save);
        if(!NT_SUCCESS(ps))LOG("station power policy apply failed=%08x; association retained\n",ps);
    }
    LinkState(c,NT_SUCCESS(result));return result;
}
static void Process(BKY_WIFI_CX *c,WIFIREQUEST request)
{
    UINT input=0,output=0;UINT16 id=WifiRequestGetMessageId(request);
    unsigned char *buffer=WifiRequestGetInOutBuffer(request,&input,&output);
    if(!buffer || input<sizeof(WDI_MESSAGE_HEADER) || output<sizeof(WDI_MESSAGE_HEADER)) {
        WifiRequestSetBytesNeeded(request,sizeof(WDI_MESSAGE_HEADER));
        WifiRequestComplete(request,STATUS_BUFFER_TOO_SMALL,0);return;
    }
    WDI_MESSAGE_HEADER header=*(WDI_MESSAGE_HEADER *)buffer;
    const unsigned char *payload=buffer+sizeof(header);unsigned bytes=input-sizeof(header);
    NTSTATUS result=STATUS_NOT_SUPPORTED;BOOLEAN task=FALSE,scan=FALSE,connect=FALSE;
    struct bky_wifi_scan_plan scan_plan;
    WdfWaitLockAcquire(c->Hardware,NULL);
    if(c->Stopping || InterlockedCompareExchange(&c->CancelCommand,0,0)) {
        ((WDI_MESSAGE_HEADER *)buffer)->Status=STATUS_CANCELLED;
        WifiRequestComplete(request,STATUS_CANCELLED,sizeof(header));WdfWaitLockRelease(c->Hardware);return;
    }
    LOG("command id=%u transaction=%u port=%u input=%u output=%u native-ready=%u\n",
        id,header.TransactionId,header.PortId,input,output,BkyWifiNativeReady(c->Device));
    /* Log structure, not peer identities, profiles or key material. */
    for(unsigned at=0,n=0;at<bytes && n<32;n++) {
        if(bytes-at<4){LOG("command truncated TLV header at=%u\n",at);break;}
        unsigned tag=bky_bss_le16(payload+at),size=bky_bss_le16(payload+at+2);
        LOG("command TLV id=%u tag=%04x bytes=%u\n",id,tag,size);
        if(size>bytes-at-4){LOG("command truncated TLV body at=%u\n",at);break;}
        if(id==WDI_SET_ADAPTER_CONFIGURATION && size && size<=4) {
            unsigned value=0;for(unsigned j=0;j<size;j++)value|=(unsigned)payload[at+4+j]<<(8*j);
            LOG("adapter policy tag=%04x scalar=%08x\n",tag,value);
        }
        at+=size+4;
    }
    switch(id) {
    case WDI_TASK_CONNECT:
    case WDI_TASK_ROAM:
        if(SelectedBss(c,payload,bytes,id==WDI_TASK_ROAM) && BkyWifiNativeReady(c->Device)) {
            result=STATUS_SUCCESS;task=TRUE;connect=TRUE;
        }
        break;
    case WDI_TASK_DISCONNECT:
    case WDI_TASK_DOT11_RESET:
    case WDI_TASK_DELETE_PEER_STATE:
        {BOOLEAN associated=BkyWifiNativeLink(c->Device)->associated!=0;
        result=BkyWifiNativeDisconnect(c->Device);LinkState(c,FALSE);task=NT_SUCCESS(result);
        if(associated && NT_SUCCESS(result))Disassociation(c);break;}
    case WDI_SET_ADD_CIPHER_KEYS:
    case WDI_SET_DELETE_CIPHER_KEYS:
        result=CipherKeys(c,payload,bytes,id==WDI_SET_DELETE_CIPHER_KEYS);break;
    case WDI_SET_CONNECTION_QUALITY: {
        UINT32 quality=0;result=ParseConnectionQuality(payload,bytes,&quality);
        if(NT_SUCCESS(result) && BkyWifiNativeLink(c->Device)->associated) {
            BOOLEAN power_save=(quality==WDI_CONNECTION_QUALITY_AUTO_POWER_SAVE);
            result=BkyWifiNativeSetPowerSave(c->Device,power_save);
        }
        /* This is a set-property response (M3), not an asynchronous task.
         * Complete the request without emitting a spurious M4 indication. */
        if(NT_SUCCESS(result))c->ConnectionQuality=quality;
        break;
    }
    case WDI_TASK_SCAN:
        if(BkyWifiNativeReady(c->Device)) {
            int parsed=bky_wifi_scan_plan_parse(payload,bytes,&scan_plan);
            result=parsed==-2?STATUS_NOT_SUPPORTED:parsed?STATUS_INVALID_PARAMETER:STATUS_SUCCESS;
            if(NT_SUCCESS(result)){task=TRUE;scan=TRUE;}
        }else result=STATUS_DEVICE_NOT_READY;
        break;
    case WDI_TASK_SET_RADIO_STATE: {
        unsigned size=0;const unsigned char *state=FindTlv(payload,bytes,WDI_TLV_RADIO_STATE_PARAMETERS,&size);
        if(state && size==1 && state[0]<=1) {
            BOOLEAN associated=BkyWifiNativeLink(c->Device)->associated!=0;
            result=BkyWifiNativeRadio(c->Device,state[0]!=0);
            if(NT_SUCCESS(result)) {
                if(!state[0]){LinkState(c,FALSE);if(associated)Disassociation(c);}
                task=TRUE;NTSTATUS indicated=RadioStatus(c,&header,state[0]!=0);
                if(!NT_SUCCESS(indicated))LOG("software radio state indication=%08x\n",indicated);
            }
        }
        break;
    }
    case WDI_TASK_SET_READY_TO_RECEIVE_INDICATIONS:
        c->IndicationsReady=1;result=STATUS_SUCCESS;task=TRUE;break;
    case WDI_SET_OPERATION_MODE:
        if(!bytes)result=STATUS_SUCCESS; /* WiFiCx fixes this adapter as station. */
        break;
    case WDI_SET_RECEIVE_PACKET_FILTER: {
        unsigned size=0;const unsigned char *filter=FindTlv(payload,bytes,WDI_TLV_PACKET_FILTER_PARAMETERS,&size);
        if(filter && size==4) {
            unsigned value=bky_bss_le32(filter);
            if(!(value&~15u)){WdfSpinLockAcquire(c->Lock);c->Receive.filter=value;WdfSpinLockRelease(c->Lock);result=STATUS_SUCCESS;}
        }
        break;
    }
    case WDI_SET_PRIVACY_EXEMPTION_LIST:
        result=PrivacyExemptions(payload,bytes);break;
    case WDI_SET_MULTICAST_LIST:
        result=MulticastList(c,payload,bytes);break;
    case WDI_GET_BSS_ENTRY_LIST:
        result=BkyWifiNativeReady(c->Device)?Indicate(c,WDI_INDICATION_BSS_ENTRY_LIST,&header,STATUS_SUCCESS,TRUE):STATUS_DEVICE_NOT_READY;
        break;
    case WDI_SET_FLUSH_BSS_ENTRY:
        BkyWifiNativeFlushBss(c->Device);result=STATUS_SUCCESS;break;
    default:break;
    }
    if(c->Stopping || InterlockedCompareExchange(&c->CancelCommand,0,0))result=STATUS_CANCELLED;
    ((WDI_MESSAGE_HEADER *)buffer)->Status=(NDIS_STATUS)result;
    WifiRequestComplete(request,result,sizeof(header));
    if(NT_SUCCESS(result) && task) {
        if(connect) {
            result=ConnectTask(c,&header,id==WDI_TASK_ROAM);
        }
        if(scan) {
            WdfWaitLockRelease(c->Hardware);
            result=ScanTask(c,&header,&scan_plan);
            WdfWaitLockAcquire(c->Hardware,NULL);
        }
        /* WiFiCx M4 uses original task ID and original transaction ID. */
        NTSTATUS notified=Indicate(c,id,&header,result,FALSE);
        LOG("task id=%u status=%08x notify=%08x\n",id,result,notified);
    }
    WdfWaitLockRelease(c->Hardware);
}
void CommandWork(WDFWORKITEM work)
{
    BKY_WIFI_CX *c=Cx(WdfWorkItemGetParentObject(work));
    for(;;) {
        WdfSpinLockAcquire(c->Lock);
        if(c->Head==c->Tail){c->Active=0;WdfSpinLockRelease(c->Lock);break;}
        BKY_CX_COMMAND command=c->Queue[c->Head++%16];
        c->CurrentHeader=command.Header;c->CurrentId=command.Id;c->CurrentActive=TRUE;
        InterlockedExchange(&c->CancelCommand,command.Cancelled);
        WdfSpinLockRelease(c->Lock);
        Process(c,command.Request);
        WdfSpinLockAcquire(c->Lock);c->CurrentActive=FALSE;WdfSpinLockRelease(c->Lock);
    }
}
void SendCommand(WDFDEVICE device,WIFIREQUEST request)
{
    BKY_WIFI_CX *c=Cx(device);BOOLEAN start=FALSE;
    UINT input=0,output=0;UINT16 id=WifiRequestGetMessageId(request);
    unsigned char *buffer=WifiRequestGetInOutBuffer(request,&input,&output);
    if(!buffer || input<sizeof(WDI_MESSAGE_HEADER) || output<sizeof(WDI_MESSAGE_HEADER)) {
        WifiRequestSetBytesNeeded(request,sizeof(WDI_MESSAGE_HEADER));WifiRequestComplete(request,STATUS_BUFFER_TOO_SMALL,0);return;
    }
    WDI_MESSAGE_HEADER header=*(WDI_MESSAGE_HEADER *)buffer;
    if(id==WDI_ABORT_TASK) {
        unsigned size=0;const unsigned char *cancel=FindTlv(buffer+sizeof(header),input-sizeof(header),WDI_TLV_CANCEL_PARAMETERS,&size);
        NTSTATUS result=STATUS_INVALID_PARAMETER;
        if(cancel && size==10) {
            unsigned oid=bky_bss_le32(cancel),transaction=bky_bss_le32(cancel+4),port=bky_bss_le16(cancel+8);
            if(oid==OID_WDI_TASK_SCAN || oid==OID_WDI_TASK_CONNECT || oid==OID_WDI_TASK_ROAM) {
                WdfSpinLockAcquire(c->Lock);
                if(c->CurrentActive && c->CurrentId==(UINT16)oid && c->CurrentHeader.TransactionId==transaction && c->CurrentHeader.PortId==port)
                    InterlockedExchange(&c->CancelCommand,1);
                for(unsigned n=c->Head;n!=c->Tail;n++) {
                    BKY_CX_COMMAND *queued=&c->Queue[n%16];
                    if(queued->Id==(UINT16)oid && queued->Header.TransactionId==transaction && queued->Header.PortId==port)queued->Cancelled=TRUE;
                }
                WdfSpinLockRelease(c->Lock);result=STATUS_SUCCESS;
            }else result=STATUS_NOT_SUPPORTED;
        }
        ((WDI_MESSAGE_HEADER *)buffer)->Status=(NDIS_STATUS)result;WifiRequestComplete(request,result,sizeof(header));return;
    }
    WdfSpinLockAcquire(c->Lock);
    if(c->Stopping){WdfSpinLockRelease(c->Lock);WifiRequestComplete(request,STATUS_DEVICE_NOT_READY,0);return;}
    if(c->Tail-c->Head==16){WdfSpinLockRelease(c->Lock);WifiRequestComplete(request,STATUS_DEVICE_BUSY,0);return;}
    BKY_CX_COMMAND *queued=&c->Queue[c->Tail++%16];
    queued->Request=request;queued->Header=header;queued->Id=id;queued->Cancelled=FALSE;
    if(!c->Active){c->Active=1;start=TRUE;}WdfSpinLockRelease(c->Lock);
    if(start)WdfWorkItemEnqueue(c->Work);
}
#include "bky-wificx-data.inc"
NTSTATUS CreateAdapter(WDFDEVICE device,NETADAPTER_INIT *init)
{
    BKY_WIFI_CX *c=Cx(device);NET_ADAPTER_DATAPATH_CALLBACKS callbacks;
    if(WifiAdapterInitGetType(init)!=WIFI_ADAPTER_EXTENSIBLE_STATION)return STATUS_NOT_SUPPORTED;
    c->ConnectionQuality=WDI_CONNECTION_QUALITY_NO_POWER_SAVE;
    NET_ADAPTER_DATAPATH_CALLBACKS_INIT(&callbacks,CreateTx,CreateRx);NetAdapterInitSetDatapathCallbacks(init,&callbacks);
    WDF_OBJECT_ATTRIBUTES a;WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a,BKY_CX_ADAPTER);
    NTSTATUS s=NetAdapterCreate(init,&a,&c->Adapter);if(!NT_SUCCESS(s))return s;
    CxAdapter(c->Adapter)->Owner=c;
    s=WifiAdapterInitialize(c->Adapter);if(!NT_SUCCESS(s))return s;
    NET_ADAPTER_LINK_LAYER_ADDRESS address;NET_ADAPTER_LINK_LAYER_ADDRESS_INIT(&address,6,c->Mac);
    NetAdapterSetPermanentLinkLayerAddress(c->Adapter,&address);NetAdapterSetCurrentLinkLayerAddress(c->Adapter,&address);
    NetAdapterSetLinkLayerMtuSize(c->Adapter,1500);
    NET_ADAPTER_LINK_LAYER_CAPABILITIES link;NET_ADAPTER_LINK_LAYER_CAPABILITIES_INIT(&link,780000000,780000000);
    NetAdapterSetLinkLayerCapabilities(c->Adapter,&link);
    NET_ADAPTER_LINK_STATE state;NET_ADAPTER_LINK_STATE_INIT_DISCONNECTED(&state);NetAdapterSetLinkState(c->Adapter,&state);
    NET_ADAPTER_TX_CAPABILITIES tx;NET_ADAPTER_TX_CAPABILITIES_INIT(&tx,1);tx.MaximumNumberOfFragments=1;
    NET_ADAPTER_RX_CAPABILITIES rx;NET_ADAPTER_RX_CAPABILITIES_INIT_SYSTEM_MANAGED(&rx,2048,1);
    NetAdapterSetDataPathCapabilities(c->Adapter,&tx,&rx);
    s=NetAdapterStart(c->Adapter);LOG("native station NetAdapterStart=%08x port=%u; link disconnected\n",s,WifiAdapterGetPortId(c->Adapter));return s;
}
NTSTATUS CreateDirect(WDFDEVICE device,WIFIDIRECT_DEVICE_INIT *init)
{UNREFERENCED_PARAMETER(device);UNREFERENCED_PARAMETER(init);return STATUS_NOT_SUPPORTED;}
NTSTATUS BkyWifiCxInit(PWDFDEVICE_INIT init)
{
    NTSTATUS s=NetDeviceInitConfig(init);LOG("NetDeviceInitConfig=%08x\n",s);
    if(NT_SUCCESS(s)){s=WifiDeviceInitConfig(init);LOG("WifiDeviceInitConfig=%08x\n",s);}
    return s;
}
NTSTATUS BkyWifiCxInitialize(WDFDEVICE device)
{
    WDF_OBJECT_ATTRIBUTES a;WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a,BKY_WIFI_CX);
    BKY_WIFI_CX *c;NTSTATUS s=WdfObjectAllocateContext(device,&a,(PVOID *)&c);if(!NT_SUCCESS(s))return s;c->Device=device;
    c->Receive.filter=15; /* Preserve ordinary native station delivery until OS sets a filter. */
    WDF_OBJECT_ATTRIBUTES_INIT(&a);a.ParentObject=device;s=WdfSpinLockCreate(&a,&c->Lock);if(!NT_SUCCESS(s))return s;
    WDF_WORKITEM_CONFIG work;WDF_WORKITEM_CONFIG_INIT(&work,CommandWork);work.AutomaticSerialization=FALSE;
    s=WdfWorkItemCreate(&work,&a,&c->Work);if(!NT_SUCCESS(s))return s;
    s=WdfWaitLockCreate(&a,&c->Hardware);if(!NT_SUCCESS(s))return s;
    WDF_WORKITEM_CONFIG_INIT(&work,DataWork);work.AutomaticSerialization=FALSE;
    s=WdfWorkItemCreate(&work,&a,&c->DataWork);if(!NT_SUCCESS(s))return s;
    WDF_TIMER_CONFIG timer;WDF_TIMER_CONFIG_INIT_PERIODIC(&timer,DataTimer,1);timer.AutomaticSerialization=FALSE;
    timer.UseHighResolutionTimer=TRUE;
    s=WdfTimerCreate(&timer,&a,&c->DataTimer);if(!NT_SUCCESS(s))return s;
    WdfTimerStart(c->DataTimer,WDF_REL_TIMEOUT_IN_MS(100));
    WIFI_DEVICE_CONFIG config;WIFI_DEVICE_CONFIG_INIT(&config,WDI_VERSION_LATEST,SendCommand,CreateAdapter,CreateDirect);
    LOG("initialize config-size=%u WDI=%08x device-type=%u\n",config.Size,config.WdiVersion,WdfDeviceWdmGetDeviceObject(device)->DeviceType);
    s=WifiDeviceInitialize(device,&config);LOG("WifiDeviceInitialize=%08x\n",s);
    if(NT_SUCCESS(s))LOG("OS WDI=%08x\n",WifiDeviceGetOsWdiVersion(device));
    return s;
}
NTSTATUS BkyWifiCxFlush(WDFDEVICE device)
{
    BKY_WIFI_CX *c=Cx(device);InterlockedExchange(&c->Stopping,1);
    InterlockedExchange(&c->CancelCommand,1);
    WdfTimerStop(c->DataTimer,TRUE);WdfWorkItemFlush(c->DataWork);WdfWorkItemFlush(c->Work);
    WdfWaitLockAcquire(c->Hardware,NULL);
    NTSTATUS result=BkyWifiNativeDisconnect(device);LinkState(c,FALSE);
    WdfWaitLockRelease(c->Hardware);
    return result;
}
void BkyWifiCxResume(WDFDEVICE device)
{
    BKY_WIFI_CX *c=Cx(device);
    WdfWaitLockAcquire(c->Hardware,NULL);
    LinkState(c,FALSE);c->LinkLost=0;
    InterlockedExchange(&c->CancelCommand,0);InterlockedExchange(&c->Stopping,0);
    WdfWaitLockRelease(c->Hardware);
    WdfTimerStart(c->DataTimer,WDF_REL_TIMEOUT_IN_MS(100));
}
NTSTATUS BkyWifiCxCapabilities(WDFDEVICE device,const unsigned char mac[6])
{
    BKY_WIFI_CX *c=Cx(device);RtlCopyMemory(c->Mac,mac,6);
    WIFI_DEVICE_CAPABILITIES dc;WIFI_DEVICE_CAPABILITIES_INIT(&dc);
    dc.HardwareRadioState=TRUE;dc.SoftwareRadioState=TRUE;dc.NumRxStreams=2;dc.NumTxStreams=2;dc.NumRadios=1;
    RtlCopyMemory(dc.FirmwareVersion,"Hi1105 05.08.03.1d",18);
    NTSTATUS s=WifiDeviceSetDeviceCapabilities(device,&dc);if(!NT_SUCCESS(s))return s;
    c->Algorithm[0].AuthAlgoId=DOT11_AUTH_ALGO_80211_OPEN;c->Algorithm[0].CipherAlgoId=DOT11_CIPHER_ALGO_NONE;
    c->Algorithm[1].AuthAlgoId=DOT11_AUTH_ALGO_RSNA_PSK;c->Algorithm[1].CipherAlgoId=DOT11_CIPHER_ALGO_CCMP;
    WIFI_STATION_CAPABILITIES station;WIFI_STATION_CAPABILITIES_INIT(&station);
    station.ScanSSIDListSize=8;station.DesiredSSIDListSize=1;station.PrivacyExemptionListSize=16;
    station.KeyMappingTableSize=1;station.DefaultKeyTableSize=4;station.SupportedQOSFlags=WDI_QOS_PROTOCOL_WMM;
    station.NumSupportedUnicastAlgorithms=2;station.UnicastAlgorithmsList=c->Algorithm;
    station.NumSupportedMulticastDataAlgorithms=2;station.MulticastDataAlgorithmsList=c->Algorithm;
    s=WifiDeviceSetStationCapabilities(device,&station);if(!NT_SUCCESS(s))return s;
    c->PhyType[0]=WDI_PHY_TYPE_HRDSSS;c->PhyType[1]=WDI_PHY_TYPE_ERP;c->PhyType[2]=WDI_PHY_TYPE_OFDM;
    static const unsigned short rates[]={2,4,11,22,12,18,24,36,48,72,96,108};
    c->PhyType[3]=WDI_PHY_TYPE_HT;
    c->PhyType[4]=WDI_PHY_TYPE_VHT;
    struct bky_wdi_phy_rate phy_rates[BKY_WDI_PHY_RATE_MAX];
    for(unsigned p=0;p<5;p++) {
        c->Phy[p].PhyType=c->PhyType[p];
        c->Phy[p].NumberDataRateEntries=p==4?bky_wdi_vht_rates(phy_rates,BKY_WDI_PHY_RATE_MAX):
            p==3?bky_wdi_ht_rates(phy_rates,BKY_WDI_PHY_RATE_MAX,40):
            p==2?8:p?RTL_NUMBER_OF(rates):4;
        for(unsigned n=0;n<c->Phy[p].NumberDataRateEntries;n++) {
            c->Phy[p].DataRateList[n].DataRateFlag=p>=3?phy_rates[n].flags:WDI_DATA_RATE_RX_RATE|WDI_DATA_RATE_TX_RATE;
            c->Phy[p].DataRateList[n].DataRateValue=p>=3?phy_rates[n].value:rates[n+(p==2?4:0)];
        }
    }
    WIFI_PHY_CAPABILITIES phy;WIFI_PHY_CAPABILITIES_INIT(&phy);phy.NumPhyTypes=5;phy.PhyInfoList=c->Phy;
    s=WifiDeviceSetPhyCapabilities(device,&phy);if(!NT_SUCCESS(s))return s;
    static const UINT32 widths2g[]={20},widths5g[]={20,40,80};
    c->BandPhy[0][0]=WDI_PHY_TYPE_HRDSSS;c->BandPhy[0][1]=WDI_PHY_TYPE_ERP;c->BandPhy[1][0]=WDI_PHY_TYPE_OFDM;
    c->BandPhy[0][2]=WDI_PHY_TYPE_HT;c->BandPhy[1][1]=WDI_PHY_TYPE_HT;c->BandPhy[1][2]=WDI_PHY_TYPE_VHT;
    for(unsigned n=0;n<BKY_WIFI_CHANNEL_COUNT;n++) {
        unsigned channel=bky_wifi_channels[n].number;
        c->Channels[n].ChannelNumber=channel;c->Channels[n].ChannelCenterFrequency=channel<=13?2407+5*channel:5000+5*channel;
    }
    for(unsigned band=0;band<2;band++) {
        c->Band[band].BandID=band?WDI_BAND_ID_5000:WDI_BAND_ID_2400;c->Band[band].BandState=TRUE;
        c->Band[band].NumValidPhyTypes=3;c->Band[band].ValidPhyTypeList=c->BandPhy[band];
        c->Band[band].NumValidChannelTypes=13;c->Band[band].ValidChannelTypes=c->Channels+13*band;
        c->Band[band].NumChannelWidths=band?RTL_NUMBER_OF(widths5g):RTL_NUMBER_OF(widths2g);
        c->Band[band].ChannelWidthList=(UINT32 *)(band?widths5g:widths2g);
    }
    WIFI_BAND_CAPABILITIES bands;WIFI_BAND_CAPABILITIES_INIT(&bands);bands.NumBands=2;bands.BandInfoList=c->Band;
    s=WifiDeviceSetBandCapabilities(device,&bands);LOG("native station capabilities=%08x; board CN2.4/5GHz, legacy/HT20/HT40/VHT80 OPEN/WPA2-CCMP; wide-band RF unverified\n",s);return s;
}
