// SPDX-License-Identifier: GPL-2.0-only
// Native Hi1105 PCIe control transport. Real firmware/ACK validation only;
// no advertised WLAN adapter until HCC/packet transport is implemented.
#include <ntddk.h>
#include <wdf.h>
#include "../../bky-connectivity/pcie-hi1105-firmware.h"
#include "../../bky-connectivity/pcie-hi1105-hcc-probe.h"
#include "../../bky-connectivity/pcie-hi1105-wifi-config.h"
#include "../../bky-connectivity/pcie-hi1105-passive-scan.h"
#include "../../bky-connectivity/pcie-hi1105-wifi-request.h"
#include "../../bky-connectivity/pcie-hi1105-data-service.h"
#ifdef BKY_WIFICX
#include "bky-wificx.h"
#endif
#define LOG(...) DbgPrintEx(DPFLTR_IHVDRIVER_ID,DPFLTR_ERROR_LEVEL,"BKYWIFI: " __VA_ARGS__)
typedef struct {PUCHAR Virtual;ULONGLONG Physical;ULONG Bytes;} BKY_WIFI_VIEW;
typedef struct {BKY_WIFI_VIEW View[8];ULONG Shared,Rings;BOOLEAN Ready,DmaReady,RadioOff,Initialized,Retained;
    unsigned char NativeMac[6];struct bky_wifi_bss Selected;unsigned DataReported,DataRxReported,DataCalls;
    ULONGLONG DataLastQpc,DataTimeMaxUs,DataGapMaxUs;
    struct bky_hcc_result Hcc;struct bky_wifi_config_result Config,Scan;} BKY_WIFI_CONTEXT;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(BKY_WIFI_CONTEXT,GetWifi)
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD AddDevice;
EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
EVT_WDF_DEVICE_D0_ENTRY D0Entry;
EVT_WDF_DEVICE_D0_EXIT D0Exit;
#ifdef BKY_WIFICX
BOOLEAN BkyWifiNativeReady(WDFDEVICE device){return GetWifi(device)->Ready && !GetWifi(device)->RadioOff;}
const struct bky_wifi_bss_cache *BkyWifiNativeBss(WDFDEVICE device){return &GetWifi(device)->Scan.bss;}
NTSTATUS BkyWifiNativeScan(WDFDEVICE device);
static NTSTATUS NativeMac(WDFDEVICE device,BKY_WIFI_CONTEXT *c)
{
    WDFKEY key;ULONG bytes=0,type=0;DECLARE_CONST_UNICODE_STRING(name,L"NativeMacAddress");
    NTSTATUS status=WdfDeviceOpenRegistryKey(device,PLUGPLAY_REGKEY_DEVICE,KEY_READ,WDF_NO_OBJECT_ATTRIBUTES,&key);
    if(!NT_SUCCESS(status))return status;
    status=WdfRegistryQueryValue(key,&name,6,c->NativeMac,&bytes,&type);WdfRegistryClose(key);
    if(!NT_SUCCESS(status) || bytes!=6 || type!=REG_BINARY || !bky_wifi_station_mac_valid(c->NativeMac))return STATUS_DEVICE_CONFIGURATION_ERROR;
    return STATUS_SUCCESS;
}
#endif
static PUCHAR Address(BKY_WIFI_CONTEXT *c,unsigned a) {
    for(unsigned i=0;i<8;i++) {
        BKY_WIFI_VIEW *v=&c->View[i];
        if(v->Virtual && a>=v->Physical && (ULONGLONG)a-v->Physical<=v->Bytes-4)
            return v->Virtual+(ULONG)((ULONGLONG)a-v->Physical);
    }
    return NULL;
}
static unsigned Read(void *context,unsigned a) {
    PUCHAR p=Address(context,a);
    if(!p || (a&3)){LOG("invalid internal read=%08x\n",a);return ~0u;}
    return READ_REGISTER_ULONG((PULONG)p);
}
static void Write(void *context,unsigned a,unsigned v) {
    PUCHAR p=Address(context,a);
    if(!p || (a&3)){LOG("invalid internal write=%08x\n",a);return;}
    WRITE_REGISTER_ULONG((PULONG)p,v);
}
static void Delay(void *context,unsigned us) {
    LARGE_INTEGER duration;(void)context;
    if(us<50)KeStallExecutionProcessor(us);
    else {duration.QuadPart=-(LONGLONG)us*10;KeDelayExecutionThread(KernelMode,FALSE,&duration);}
}
static void Sync(void *context,void *memory,unsigned bytes) {
    BKY_WIFI_CONTEXT *c=context;
    if((PUCHAR)memory<c->View[2].Virtual || bytes>0x100000 ||
       (PUCHAR)memory>c->View[2].Virtual+0x100000-bytes) {
        LOG("internal DMA pool synchronization range rejected\n");return;
    }
    // The reserved RAM pool has exactly one OS mapping, PAGE_WRITECOMBINE:
    // uncached CPU accesses, with writes combined. MMIO remains PAGE_NOCACHE.
    // There is no WDF allocation/free or cached alias to these inherited pages.
    // Publish payload/descriptor writes before ringing the device doorbell,
    // and order completion reads before inspecting device-written buffers.
    KeMemoryBarrier();
}
#ifdef BKY_WIFICX
NTSTATUS BkyWifiNativeScan(WDFDEVICE device)
{
    BKY_WIFI_CONTEXT *c=GetWifi(device);
    if(!c->Ready || c->RadioOff || !c->Scan.station_sent)return STATUS_DEVICE_NOT_READY;
    if(c->Scan.link.associated)return STATUS_DEVICE_BUSY;
    struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
    int result=bky_wifi_request(&hcc,c->View[2].Virtual,&c->Scan,NULL);
    unsigned bands[2]={0,0};
    for(unsigned n=0;n<c->Scan.bss.count;n++)bands[c->Scan.bss.entry[n].channel>14]++;
    LOG("native scan bands2.4=%u bands5=%u configured-channels=%u\n",bands[0],bands[1],BKY_WIFI_CHANNEL_COUNT);
    LOG("native scan raw2.4=%u raw5=%u raw-other=%u rejected2.4=%u rejected5=%u rejected-other=%u other-scope=%u\n",
        c->Scan.scan_raw_bands[0],c->Scan.scan_raw_bands[1],c->Scan.scan_raw_bands[2],
        c->Scan.scan_rejected_bands[0],c->Scan.scan_rejected_bands[1],c->Scan.scan_rejected_bands[2],c->Scan.scan_other_scope);
    LOG("WiFiCx native scan result=%d complete=%u status=%u cache=%u recycled=%u guard=%u BME-off=%u\n",
        result,c->Scan.scan_complete,c->Scan.scan_status,c->Scan.bss.count,
        c->Scan.completion.rx_reposted,c->Scan.guard_ok,c->Scan.bme_restored);
    LOG("scan channels mask2g=%x valid2g=%x time2g-us=%u rx2g-us=%u mask5g=%x valid5g=%x time5g-us=%u rx5g-us=%u invalid=%u cookie=%I64u stale=%u\n",
        c->Scan.scan_chan_mask[0],c->Scan.scan_chan_valid[0],c->Scan.scan_chan_time_us[0],c->Scan.scan_chan_rx_us[0],
        c->Scan.scan_chan_mask[1],c->Scan.scan_chan_valid[1],c->Scan.scan_chan_time_us[1],c->Scan.scan_chan_rx_us[1],
        c->Scan.scan_chan_invalid,c->Scan.scan_cookie,c->Scan.scan_stale_completions);
    LOG("scan queues rounds=%u success=%u next-sequence=%u wait-ms=%u TX=%x/%x completed=%u pending=%u RX=%u/%u invalid=%u IRQ=%x FIFO=%x fault=%x event=%x\n",
        c->Scan.scan_rounds,c->Scan.scan_successes,c->Scan.next_sequence,c->Scan.wait_ms,
        c->Scan.tx_rd,c->Scan.tx_wr,c->Scan.completion.tx_packets,c->Scan.completion.tx_pending[9],
        c->Scan.completion.rx_head,c->Scan.completion.rx_tail,c->Scan.completion.invalid,
        c->Scan.completion.irq,c->Scan.completion.status,c->Scan.gerror,c->Scan.event_prod);
    LOG("RX visibility pending=%u polls=%u recovered=%u empty-drops=%u invalid-drops=%u\n",
        c->Scan.rx_pending_pages,c->Scan.rx_pending_polls,c->Scan.rx_pending_recovered,
        c->Scan.rx_empty_drops,c->Scan.rx_invalid_drops);
    if(result==-124 || result==-126)c->Ready=FALSE;
    return result?STATUS_IO_DEVICE_ERROR:STATUS_SUCCESS;
}
const struct bky_wifi_link *BkyWifiNativeLink(WDFDEVICE device){return &GetWifi(device)->Scan.link;}
const struct bky_wifi_station_info *BkyWifiNativeInfo(WDFDEVICE device){return &GetWifi(device)->Scan.info;}
static NTSTATUS NativeResult(BKY_WIFI_CONTEXT *c,int result)
{
    if(result==-124 || result==-125 || result==-126 || result==-136 || result==-139) {
        struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
        int stopped=bky_wifi_dma_stop(&hcc,&c->Scan);
        LOG("fatal transport stop=%d; pinned DMA domain retained\n",stopped);c->Ready=FALSE;
    }
    return result?STATUS_IO_DEVICE_ERROR:STATUS_SUCCESS;
}
NTSTATUS BkyWifiNativeQueryInfo(WDFDEVICE device,BOOLEAN expire)
{
    BKY_WIFI_CONTEXT *c=GetWifi(device);
    if(expire){c->Scan.info.pending=0;return STATUS_SUCCESS;}
    if(!c->Ready || c->RadioOff || !c->Scan.link.associated)return STATUS_DEVICE_NOT_READY;
    if(c->Scan.info.pending)return STATUS_DEVICE_BUSY;
    struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
    return NativeResult(c,bky_wifi_station_request(&hcc,c->View[2].Virtual,&c->Scan,
        &c->Selected,BKY_WIFI_QUERY_INFO,c->NativeMac));
}
NTSTATUS BkyWifiNativeScanVisit(WDFDEVICE device,const struct bky_wifi_scan_request *request,BOOLEAN append)
{
    BKY_WIFI_CONTEXT *c=GetWifi(device);
    if(!c->Ready || c->RadioOff || !c->Scan.station_sent)return STATUS_DEVICE_NOT_READY;
    struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
    unsigned connected=c->Scan.link.associated;
    int result=0;
    if(!connected)result=bky_wifi_request_core(&hcc,c->View[2].Virtual,&c->Scan,0,0,5,0,0,0,0);
    if(!result)result=bky_wifi_scan_visit(&hcc,c->View[2].Virtual,&c->Scan,request,append);
    if(!result && !connected)result=bky_wifi_request_core(&hcc,c->View[2].Virtual,&c->Scan,0,0,6,0,0,0,0);
    return NativeResult(c,result);
}
NTSTATUS BkyWifiNativeDisconnect(WDFDEVICE device)
{
    BKY_WIFI_CONTEXT *c=GetWifi(device);struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
    int stopped=bky_wifi_dma_stop(&hcc,&c->Scan);
    if(stopped)return NativeResult(c,stopped);
    if(c->Scan.link.associated)LOG("link totals tx=%u rx=%u dropped=%u RX-native=%u TX-complete=%u data-events=%u rejected=%u DDR-events=%u\n",
        c->Scan.data.transmitted,c->Scan.data.received,c->Scan.data.dropped,
        c->Scan.completion.rx_packets,c->Scan.completion.tx_packets,c->Scan.data_reports,
        c->Scan.data_rejected,c->Scan.native_rx_types[14]);
    c->Scan.link.associated=c->Scan.link.authorized=c->Scan.link.key_mask=c->Scan.link.group_key_mask=0;
    c->Scan.info=(struct bky_wifi_station_info){0};
    if(!c->Ready)return STATUS_DEVICE_NOT_READY;
    if(!c->Scan.peer_sent)return STATUS_SUCCESS;
    int result=bky_wifi_station_request(&hcc,c->View[2].Virtual,&c->Scan,&c->Selected,BKY_WIFI_IDLE,c->NativeMac);
    if(!result)result=bky_wifi_station_request(&hcc,c->View[2].Virtual,&c->Scan,&c->Selected,BKY_WIFI_DELETE,c->NativeMac);
    LOG("native station teardown=%d peer-present=%u guard=%u BME-off=%u\n",result,c->Scan.peer_sent,c->Scan.guard_ok,c->Scan.bme_restored);
    return NativeResult(c,result);
}
void BkyWifiNativeFlushBss(WDFDEVICE device)
{
    GetWifi(device)->Scan.bss=(struct bky_wifi_bss_cache){0};
}
NTSTATUS BkyWifiNativeRadio(WDFDEVICE device,BOOLEAN enabled)
{
    BKY_WIFI_CONTEXT *c=GetWifi(device);
    if(!c->Ready)return STATUS_DEVICE_NOT_READY;
    if((!c->RadioOff)==(!!enabled))return STATUS_SUCCESS;
    NTSTATUS status=BkyWifiNativeDisconnect(device);if(!NT_SUCCESS(status))return status;
    struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
    int result=bky_wifi_request_core(&hcc,c->View[2].Virtual,&c->Scan,0,0,enabled?101:103,0,0,0,0);
    if(!result && enabled)result=bky_wifi_request(&hcc,c->View[2].Virtual,&c->Scan,c->NativeMac);
    if(!result){c->RadioOff=!enabled;BkyWifiNativeFlushBss(device);}
    LOG("software radio enabled=%u native-VAP-result=%d guard=%u DMA-stopped=%u\n",
        enabled,result,c->Scan.guard_ok,!c->Scan.dma_running);
    return NativeResult(c,result);
}
NTSTATUS BkyWifiNativeJoin(WDFDEVICE device,const struct bky_wifi_bss *bss,const struct bky_wifi_profile *profile,
    volatile LONG *cancelled)
{
    struct bky_wifi_bss selected=*bss;bss=&selected;
    BKY_WIFI_CONTEXT *c=GetWifi(device);
    if(!c->Ready || c->RadioOff || !c->Scan.station_sent)return STATUS_DEVICE_NOT_READY;
    if(!bky_wifi_profile_matches(bss,profile))return STATUS_NOT_SUPPORTED;
    NTSTATUS status=BkyWifiNativeDisconnect(device);if(!NT_SUCCESS(status))return status;
    c->Selected=*bss;c->DataCalls=0;c->DataLastQpc=c->DataTimeMaxUs=c->DataGapMaxUs=0;
    RtlZeroMemory(&c->Scan.link,sizeof(c->Scan.link));
    RtlZeroMemory(&c->Scan.data,sizeof(c->Scan.data));c->DataReported=0;c->Scan.link.profile=*profile;
    RtlZeroMemory(&c->Scan.ba,sizeof(c->Scan.ba));
    RtlCopyMemory(c->Scan.link.peer,bss->bssid,6);RtlCopyMemory(c->Scan.link.own,c->NativeMac,6);
    struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
    struct bky_wifi_phy offered={0};
    if(bky_wifi_phy_ies(bss->ies,bss->ie_bytes,bss->channel,1,80,&offered))
        LOG("source PHY offer protocol=%u width=%u MHz NSS=%u; device validation pending\n",offered.protocol,offered.width_mhz,offered.nss);
    else {offered.protocol=bky_wifi_legacy_protocol(bss);offered.width_mhz=20;offered.nss=1;}
    static const unsigned operations[]={
        BKY_WIFI_RATES,BKY_WIFI_JOIN,BKY_WIFI_DTIM,BKY_WIFI_JOIN_STATE,
        BKY_WIFI_PEER,BKY_WIFI_PORT_INIT,BKY_WIFI_AUTH_STATE,BKY_WIFI_AUTH,
        BKY_WIFI_USER_AUTH,BKY_WIFI_AUTH_DONE,BKY_WIFI_ASSOC_STATE,BKY_WIFI_ASSOC,
        BKY_WIFI_NSS,BKY_WIFI_USER_CAP,BKY_WIFI_USER_INFO,BKY_WIFI_USER_RATE,
        BKY_WIFI_VAP_INFO,BKY_WIFI_USER_ASSOC,BKY_WIFI_UP,BKY_WIFI_NOTIFY_ALG};
    /* Synchronize the station address after scan completion, before join. */
    int result=bky_wifi_request(&hcc,c->View[2].Virtual,&c->Scan,c->NativeMac);
    if(result)return STATUS_IO_DEVICE_ERROR;
    result=bky_wifi_station_request_phy(&hcc,c->View[2].Virtual,&c->Scan,bss,
        BKY_WIFI_CLEAR_CHANNEL_CAL,c->NativeMac,&offered);
    if(result)return NativeResult(c,result);
    for(unsigned n=0;n<RTL_NUMBER_OF(operations);n++) {
        if(cancelled && InterlockedCompareExchange(cancelled,0,0)) {
            BkyWifiNativeDisconnect(device);return STATUS_CANCELLED;
        }
        unsigned operation=operations[n];c->Scan.link.stage=operation;
        result=bky_wifi_station_request_phy(&hcc,c->View[2].Virtual,&c->Scan,bss,operation,c->NativeMac,&offered);
        LOG("station step=%u/%u op=%u result=%d auth=%u/%u assoc=%u/%u aid=%u mgmt=%u guard=%u BME-off=%u\n",
            n+1,(unsigned)RTL_NUMBER_OF(operations),operation,result,c->Scan.auth_reply,c->Scan.auth_status,
            c->Scan.link.assoc_reply,c->Scan.link.assoc_status,c->Scan.link.aid,c->Scan.mgmt_reports,c->Scan.guard_ok,c->Scan.bme_restored);
        if(result)break;
        if(operation==BKY_WIFI_ASSOC && c->Scan.link.phy_active &&
           (c->Scan.link.phy.width_mhz!=offered.width_mhz || c->Scan.link.phy.bandwidth!=offered.bandwidth ||
            c->Scan.link.phy.protocol!=offered.protocol)) {
            int synced=bky_wifi_station_sync_channel_phy(&hcc,c->View[2].Virtual,&c->Scan,bss,c->NativeMac);
            LOG("native association bandwidth adjustment offer=%u/%u accepted=%u/%u sync=%d\n",
                offered.width_mhz,offered.bandwidth,c->Scan.link.phy.width_mhz,c->Scan.link.phy.bandwidth,synced);
            if(synced){result=synced;break;}
        }
    }
    if(cancelled && InterlockedCompareExchange(cancelled,0,0)) {
        BkyWifiNativeDisconnect(device);return STATUS_CANCELLED;
    }
    if(!result){c->Scan.link.associated=1;c->Scan.link.authorized=profile->cipher?0:1;}
    else c->Scan.link.associated=c->Scan.link.authorized=0;
    if(!result)result=bky_wifi_dma_start(&hcc,&c->Scan);
    LOG("native connect result=%d channel=%u auth=%u cipher=%u associated=%u authorized=%u fault=%x event=%x\n",
        result,bss->channel,profile->auth,profile->cipher,c->Scan.link.associated,c->Scan.link.authorized,c->Scan.gerror,c->Scan.event_prod);
    return NativeResult(c,result);
}
NTSTATUS BkyWifiNativeSetPowerSave(WDFDEVICE device,BOOLEAN enabled)
{
    BKY_WIFI_CONTEXT *c=GetWifi(device);
    if(!c->Ready || !c->Scan.link.associated)return STATUS_DEVICE_NOT_READY;
    struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
    int result=bky_wifi_station_request(&hcc,c->View[2].Virtual,&c->Scan,&c->Selected,
        enabled?BKY_WIFI_POWER_MODE_FAST:BKY_WIFI_POWER_MODE_OFF,c->NativeMac);
    if(!result)result=bky_wifi_station_request(&hcc,c->View[2].Virtual,&c->Scan,&c->Selected,
        enabled?BKY_WIFI_POWER_SAVE_ON:BKY_WIFI_POWER_SAVE_OFF,c->NativeMac);
    LOG("native station power-save=%u result=%d guard=%u BME-off=%u\n",
        enabled,result,c->Scan.guard_ok,c->Scan.bme_restored);
    return NativeResult(c,result);
}
NTSTATUS BkyWifiNativeKey(WDFDEVICE device,const struct bky_wifi_key *key,BOOLEAN remove)
{
    BKY_WIFI_CONTEXT *c=GetWifi(device);if(!c->Ready || c->RadioOff)return STATUS_DEVICE_NOT_READY;
    struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
    int result=bky_wifi_key_request(&hcc,c->View[2].Virtual,&c->Scan,&c->Selected,key,remove);
    LOG("native CCMP key operation remove=%u pairwise=%u slot=%u result=%d; material omitted\n",remove,key->pairwise,key->index,result);
    if(!result)bky_wifi_link_key_update(&c->Scan.link,key,remove);
    return NativeResult(c,result);
}
static unsigned long long DataCounter(void *context)
{(void)context;return (unsigned long long)KeQueryPerformanceCounter(NULL).QuadPart;}
NTSTATUS BkyWifiNativeService(WDFDEVICE device,const struct bky_wifi_tx_frame *tx,unsigned count,
    struct bky_wifi_ethernet *rx,unsigned capacity,unsigned *received)
{
    *received=0;BKY_WIFI_CONTEXT *c=GetWifi(device);
    if(!c->Ready || c->RadioOff || !c->Scan.link.associated)return STATUS_DEVICE_NOT_READY;
    struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync,DataCounter};
    LARGE_INTEGER frequency,start=KeQueryPerformanceCounter(&frequency);
    if(frequency.QuadPart>0)c->Scan.ba.now_ms=(ULONGLONG)(start.QuadPart/frequency.QuadPart)*1000+
        (ULONGLONG)(start.QuadPart%frequency.QuadPart)*1000/(ULONGLONG)frequency.QuadPart;
    int result=bky_wifi_data_batch(&hcc,c->View[2].Virtual,&c->Scan,tx,count,rx,capacity,received);
    LARGE_INTEGER end=KeQueryPerformanceCounter(NULL);ULONGLONG elapsed_us=0;
    c->DataCalls++;
    if(frequency.QuadPart>0 && end.QuadPart>=start.QuadPart) {
        elapsed_us=(ULONGLONG)(end.QuadPart-start.QuadPart)*1000000/(ULONGLONG)frequency.QuadPart;
        if(c->DataTimeMaxUs<elapsed_us)c->DataTimeMaxUs=elapsed_us;
        if(c->DataLastQpc && (ULONGLONG)start.QuadPart>=c->DataLastQpc) {
            ULONGLONG gap=((ULONGLONG)start.QuadPart-c->DataLastQpc)*1000000/(ULONGLONG)frequency.QuadPart;
            if(c->DataGapMaxUs<gap)c->DataGapMaxUs=gap;
        }
        c->DataLastQpc=(ULONGLONG)end.QuadPart;
    }
    unsigned progress=c->Scan.data.transmitted+c->Scan.data.received;
    unsigned reports=c->Scan.data_reports;
    if(reports!=c->DataRxReported && (reports<=4 || reports-c->DataRxReported>=1024)) {
        c->DataRxReported=reports;const unsigned char *p=c->Scan.last_data_header;
        LOG("RX data events=%u rejected=%u HCC=%02x/%02x length=%u pad=%u FRW=%u/%u/%u MAC-length=%u frame-length=%u FC=%02x/%02x\n",
            reports,c->Scan.data_rejected,p[0],p[2],bky_bss_le16(p+3)>>4,(p[3]>>2)&3,
            p[6],p[7],p[8],p[12]&63,bky_bss_le16(p+13),p[28],p[29]);
    }
    if(result || (progress && progress!=c->DataReported &&
       (progress<=8 || !c->DataReported || progress-c->DataReported>=1024))) {
        c->DataReported=progress;
        LOG("data service=%d tx=%u rx=%u drops=%u guard=%u DMA-running=%u command-state-valid=%u\n",
        result,c->Scan.data.transmitted,c->Scan.data.received,c->Scan.data.dropped,c->Scan.guard_ok,c->Scan.dma_running,c->Scan.bme_restored);
        LOG("data timing calls=%u service-us=%llu max-service-us=%llu max-gap-us=%llu\n",
            c->DataCalls,elapsed_us,c->DataTimeMaxUs,c->DataGapMaxUs);
        LOG("data batch TX=%u RX=%u staged-capacity=%u\n",count,*received,capacity);
        LOG("BA management requests=%u responses=%u delba=%u\n",c->Scan.ba_actions[0],c->Scan.ba_actions[1],c->Scan.ba_actions[2]);
        LOG("BA receiver accepted=%u response-DMA=%u sync-DMA=%u duplicate=%u old=%u expiry=%u skipped=%u BAR=%u AMSDU-rejected=%u\n",
            c->Scan.ba.accepted,c->Scan.ba.responses,c->Scan.ba.syncs,c->Scan.ba.duplicate,
            c->Scan.ba.old,c->Scan.ba.expired,c->Scan.ba.skipped,c->Scan.ba.bars,c->Scan.ba.amsdu_rejected);
        if(frequency.QuadPart>0)LOG("data split device-us=%llu guard-us=%llu\n",
            c->Scan.data_device_ticks*1000000/(ULONGLONG)frequency.QuadPart,
            c->Scan.data_guard_ticks*1000000/(ULONGLONG)frequency.QuadPart);
    }
    return NativeResult(c,result);
}
#endif
NTSTATUS Prepare(WDFDEVICE device,WDFCMRESLIST raw,WDFCMRESLIST translated) {
    BKY_WIFI_CONTEXT *c=GetWifi(device);ULONG found=0;(void)raw;
    static const ULONGLONG physical[8]={0xf8800000,0xf9000000,0,0xee200000,0xee080000,0xee264000,0xf8000000,0xf8400000};
    static const ULONG bytes[8]={0x800000,0x4000,0x100000,0x60000,0x2000,0x1000,0x1000,0x1000};
    for(unsigned n=0;n<8;n++)if(c->View[n].Virtual || c->View[n].Bytes)return STATUS_INVALID_DEVICE_STATE;
    for(ULONG i=0;i<WdfCmResourceListGetCount(translated);i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r=WdfCmResourceListGetDescriptor(translated,i);
        if(!r || r->Type!=CmResourceTypeMemory)continue;
        unsigned slot=8;
        for(unsigned n=0;n<8;n++)if(n!=2 && r->u.Memory.Start.QuadPart==physical[n] && r->u.Memory.Length==bytes[n])slot=n;
        if(r->u.Memory.Length==0x100000 && !(r->u.Memory.Start.QuadPart&4095) &&
           r->u.Memory.Start.QuadPart>=0xd0207000 && r->u.Memory.Start.QuadPart<=0xd4100000)slot=2;
        if(slot==8 || c->View[slot].Bytes)goto invalid;
        c->View[slot].Physical=r->u.Memory.Start.QuadPart;c->View[slot].Bytes=r->u.Memory.Length;found++;
    }
    if(!c->View[0].Bytes || !c->View[1].Bytes || (found!=2 && found!=8))goto invalid;
    if(found==2)for(unsigned n=2;n<8;n++)if(c->View[n].Bytes)goto invalid;
    for(unsigned n=0;n<8;n++)if(c->View[n].Bytes) {
        PHYSICAL_ADDRESS pa;pa.QuadPart=c->View[n].Physical;
        /* Only slot2 is reserved DMA RAM. Device registers must retain their
         * strict uncached mapping. Do not create a second alias of the pool. */
        ULONG protection=PAGE_READWRITE|(n==2?PAGE_WRITECOMBINE:PAGE_NOCACHE);
        c->View[n].Virtual=MmMapIoSpaceEx(pa,c->View[n].Bytes,protection);
        if(!c->View[n].Virtual)goto invalid;
    }
    c->DmaReady=found==8;
    LOG("PrepareHardware mapped=%lu protected-DMA=%u pool=%llx; no IRQ/GPIO claim\n",found,c->DmaReady,c->View[2].Physical);
    if(c->DmaReady)LOG("v140 DMA RAM single write-combined uncached mapping VA=%p; register mappings unchanged\n",c->View[2].Virtual);
#ifdef BKY_WIFICX
    NTSTATUS status=NativeMac(device,c);
    if(NT_SUCCESS(status))status=BkyWifiCxCapabilities(device,c->NativeMac);
    if(!NT_SUCCESS(status)){LOG("WiFiCx capabilities/native MAC failed=%08x\n",status);goto invalid;}
#endif
    return STATUS_SUCCESS;
invalid:
    for(unsigned n=0;n<8;n++) {
        if(c->View[n].Virtual)MmUnmapIoSpace(c->View[n].Virtual,c->View[n].Bytes);
        RtlZeroMemory(&c->View[n],sizeof(c->View[n]));
    }
    return STATUS_DEVICE_CONFIGURATION_ERROR;
}
NTSTATUS Release(WDFDEVICE device,WDFCMRESLIST resources) {
    BKY_WIFI_CONTEXT *c=GetWifi(device);(void)resources;c->Ready=FALSE;
    if(c->Scan.dma_running) {
        struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
        if(bky_wifi_dma_stop(&hcc,&c->Scan))return STATUS_IO_DEVICE_ERROR;
    }
    c->DmaReady=FALSE;
    for(unsigned n=0;n<8;n++) {
        if(c->View[n].Virtual)MmUnmapIoSpace(c->View[n].Virtual,c->View[n].Bytes);
        RtlZeroMemory(&c->View[n],sizeof(c->View[n]));
    }
    return STATUS_SUCCESS;
}
NTSTATUS D0Entry(WDFDEVICE device,WDF_POWER_DEVICE_STATE previous) {
    BKY_WIFI_CONTEXT *c=GetWifi(device);unsigned host,shared[16];(void)previous;
    ULONG retained_shared=c->Shared,retained_rings=c->Rings;
    struct bky_pcie_apb_io io={c,Read,Write,Delay};
    struct bky_wifi_firmware fw={0};struct bky_wifi_message_result result;
    c->Ready=FALSE;
    if(!c->View[0].Virtual || !c->View[1].Virtual || !bky_wifi_translate(0x400072e4,4,&host))return STATUS_DEVICE_NOT_READY;
    c->Shared=Read(c,host);
    if(!c->Shared || (c->Shared&3) || !bky_wifi_translate(c->Shared,sizeof(shared),&host))return STATUS_DEVICE_NOT_READY;
    for(unsigned i=0;i<16;i++)shared[i]=Read(c,host+4*i);
    c->Rings=shared[0];
    if(c->Initialized) {
        /* A retained radio keeps its completion-owned DMA pages and queue
         * cursors. Re-running cold initialization would overwrite that pool.
         * Lost firmware/platform power needs a platform restart, not a
         * fabricated resume or a blind radio reset. */
        if(!c->Retained || !c->DmaReady || c->Shared!=retained_shared || c->Rings!=retained_rings ||
           (Read(c,0xf8000004)&7)!=2 || (Read(c,0xf8400004)&7)!=2 ||
           Read(c,0xee200024)!=13 || (Read(c,0xee080004)&3)!=3 ||
           (Read(c,0xee200060)^Read(c,0xee200064)) || Read(c,0xee2100a8))return STATUS_DEVICE_NOT_READY;
        c->Retained=FALSE;
        struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
        int resumed=bky_wifi_request(&hcc,c->View[2].Virtual,&c->Scan,c->NativeMac);
        if(resumed)return STATUS_DEVICE_NOT_READY;
        c->Ready=TRUE;
#ifdef BKY_WIFICX
        BkyWifiCxResume(device);
#endif
        LOG("retained D0 resume previous=%u; original DMA queues preserved, station disconnected\n",previous);
        return STATUS_SUCCESS;
    }
    LOG("D0 real firmware shared=%08lx rings=%08lx LLT=%08x/%08x\n",c->Shared,c->Rings,shared[1],shared[2]);
    int status=bky_wifi_host_ready(&io,&fw,c->Rings,&result);
    LOG("HOST_READY result=%d sent=%u ack=%u wait-ms=%u messages=%u\n",status,result.sent,result.ack,result.wait_ms,result.count);
    for(unsigned i=0;i<result.count;i++)LOG("message[%u]=%08x\n",i,result.messages[i]);
    if(status || !result.ack)return STATUS_IO_DEVICE_ERROR;
    if(c->DmaReady) {
        struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
        status=bky_hcc_probe(&hcc,c->View[2].Virtual,c->View[2].Bytes,0x80000000,&c->Hcc);
        LOG("v127 HCC result=%d stage=%u TX=%x/%x RX=%x packets=%u loop=%u stop=%u guard=%u BME-restored=%u event=%x\n",
            status,c->Hcc.stage,c->Hcc.tx_rd,c->Hcc.tx_wr,c->Hcc.rx_rd,c->Hcc.packets,c->Hcc.loop_received,
            c->Hcc.stop_received,c->Hcc.guard_ok,c->Hcc.bme_restored,c->Hcc.event_prod);
        if(status || !c->Hcc.loop_received || !c->Hcc.stop_received || !c->Hcc.guard_ok || !c->Hcc.bme_restored)return STATUS_IO_DEVICE_ERROR;
        status=bky_wifi_config_probe(&hcc,c->View[2].Virtual,&c->Hcc,&c->Config);
        LOG("v127 native config result=%d stage=%u TX=%x/%x RX=%x packets=%u events=%u version-received=%u DBB=%08x wait-ms=%u guard=%u BME-restored=%u error=%x event=%x\n",
            status,c->Config.stage,c->Config.tx_rd,c->Config.tx_wr,c->Config.rx_rd,c->Config.packets,c->Config.events,
            c->Config.version_received,c->Config.version,c->Config.wait_ms,c->Config.guard_ok,c->Config.bme_restored,
            c->Config.gerror,c->Config.event_prod);
        LOG("v127 initialization: posted-RX=%u INI-sent=%u WLAN_READY=%u messages=%u\n",
            c->Hcc.rx_count,c->Config.customization_sent,c->Config.wlan_ready,c->Config.control_count);
        LOG("v127 cold-init sent=%u/%u last-type=%u last-sub=%u last-cfg=%u ready-wait-ms=%u\n",
            c->Config.cold_sent,c->Config.cold_total,c->Config.cold_type,c->Config.cold_sub,
            c->Config.cold_cfg,c->Config.ready_wait_ms);
        LOG("calibration retained RF=%u packets=%u sequence=%u errors=%u bytes=%u snapshot=%p size=%u\n",
            c->Config.calibration.rf,c->Config.calibration.packets,c->Config.calibration.sequence,
            c->Config.calibration.errors,c->Config.calibration.bytes,c->Config.calibration.native,
            (unsigned)sizeof(c->Config.calibration.native));
        for(unsigned n=0;n<c->Config.calibration.rf && n<2;n++) {
            const unsigned char *p=c->Config.calibration.native[n]+0x524c;
            /* Offsets independently confirmed by original
             * hmac_print_mp15_base_band_result, not inferred coefficients. */
            LOG("calibration RF%u hardware-status=%x save-all=%u RC=%x C=%x R=%x classA=%x classB=%x close-FEM=%u\n",
                n,bky_wifi_config_u32(p+4),p[0x693],p[12],p[14],p[13],p[8],p[9],p[0x697]);
        }
        struct bky_edma_completion *done=&c->Config.completion;
        LOG("v127 EDMA calls=%u acks=%u first-irq=%x first-fifo=%x last-irq=%x last-fifo=%x RX-pairs=%u TX-pairs=%u RX-packets=%u TX-packets=%u partial=%u invalid=%u\n",
            done->calls,done->acks,done->first_irq,done->first_status,done->irq,done->status,
            done->rx_pairs,done->tx_pairs,done->rx_packets,done->tx_packets,done->partial,done->invalid);
        for(unsigned n=0;n<4;n++)LOG("v127 EDMA channel[%u] count=%x address=%08x%08x\n",n,done->count[n],done->high[n],done->low[n]);
        for(unsigned n=0;n<c->Config.control_count;n++)
            LOG("v127 initialization message[%u]=%08x\n",n,c->Config.control_messages[n]);
        for(unsigned n=0;n<c->Config.rx_count;n++)if(c->Config.headers[n])
            LOG("v127 RX[%u] header=%08x nest=%u sub=%u vap=%u cfg=%u bytes=%u\n",n,c->Config.headers[n],
                c->Config.nest[n],c->Config.sub[n],c->Config.vaps[n],c->Config.cfgid[n],c->Config.length[n]);
        /* Keep the functioning control transport available after an optional
         * query timeout. A producer-shutdown/guard failure is fatal to D0. */
        if(status==-124 || status==-126)return STATUS_IO_DEVICE_ERROR;
        if(!status && c->Config.version_received) {
            status=bky_wifi_passive_probe(&hcc,c->View[2].Virtual,&c->Config,&c->Scan);
            LOG("v127 passive scan result=%d stage=%u requested=%u complete=%u status=%u reports=%u TX=%x/%x RX=%x wait-ms=%u guard=%u BME-restored=%u error=%x event=%x\n",
                status,c->Scan.stage,c->Scan.scan_requested,c->Scan.scan_complete,c->Scan.scan_status,c->Scan.scan_reports,
                c->Scan.tx_rd,c->Scan.tx_wr,c->Scan.rx_rd,c->Scan.wait_ms,c->Scan.guard_ok,c->Scan.bme_restored,
                c->Scan.gerror,c->Scan.event_prod);
            LOG("v127 scan completion RX=%u TX=%u pairs=%u/%u irq=%x fifo=%x invalid=%u\n",
                c->Scan.completion.rx_packets,c->Scan.completion.tx_packets,c->Scan.completion.rx_pairs,
                c->Scan.completion.tx_pairs,c->Scan.completion.irq,c->Scan.completion.status,c->Scan.completion.invalid);
            LOG("v127 RX lifecycle completed=%u posted=%u recycled=%u outstanding=%u budget-yields=%u scans=%u/%u\n",
                c->Scan.completion.rx_head,c->Scan.completion.rx_tail,c->Scan.completion.rx_reposted,
                c->Scan.completion.rx_tail-c->Scan.completion.rx_head,c->Scan.completion.budget_yields,
                c->Scan.scan_successes,c->Scan.scan_rounds);
            LOG("v127 HCC main WIFI=%u OAM=%u TEST=%u CHR=%u CUSTOM=%u BUS=%u\n",
                c->Scan.hcc_main_count[0],c->Scan.hcc_main_count[1],c->Scan.hcc_main_count[2],
                c->Scan.hcc_main_count[3],c->Scan.hcc_main_count[4],c->Scan.hcc_main_count[5]);
            LOG("v127 BSS cache count=%u reports=%u updates=%u ignored=%u full=%u\n",
                c->Scan.bss.count,c->Scan.bss.reports,c->Scan.bss.updates,c->Scan.bss.ignored,c->Scan.bss.full);
            for(unsigned n=0;n<c->Scan.bss.count;n++) {
                struct bky_wifi_bss *bss=&c->Scan.bss.entry[n];
                LOG("v127 BSS[%u] channel=%u RSSI=%d SSID-bytes=%u IE-bytes=%u interval=%u capability=%x RSN=%u WPA=%u observations=%u\n",
                    n,bss->channel,bss->rssi,bss->ssid_bytes,bss->ie_bytes,bss->interval,bss->capability,
                    bss->rsn,bss->wpa,bss->observations);
            }
            for(unsigned n=0;n<c->Scan.rx_count;n++)if(c->Scan.seen[n] && !c->Config.seen[n])
                LOG("v127 scan RX[%u] header=%08x nest=%u sub=%u vap=%u cfg=%u bytes=%u\n",n,c->Scan.headers[n],
                    c->Scan.nest[n],c->Scan.sub[n],c->Scan.vaps[n],c->Scan.cfgid[n],c->Scan.length[n]);
            for(unsigned n=0;n<c->Scan.scan_reports && n<8;n++) {
                LOG("v127 scan report[%u] bytes=%u\n",n,c->Scan.scan_report_length[n]);
                for(unsigned at=0;at<c->Scan.scan_report_length[n] && at<96;at+=16) {
                    unsigned char *p=c->Scan.scan_report_prefix[n]+at;
                    LOG("v127 scan bytes[%u:%u] %02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x\n",
                        n,at,p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7],p[8],p[9],p[10],p[11],p[12],p[13],p[14],p[15]);
                }
            }
            if(status==-124 || status==-126)return STATUS_IO_DEVICE_ERROR;
#ifdef BKY_WIFICX
            if(status)return STATUS_DEVICE_NOT_READY;
            status=bky_wifi_request(&hcc,c->View[2].Virtual,&c->Scan,c->NativeMac);
            LOG("WiFiCx own native station MAC send=%d TX-done=%u guard=%u BME-off=%u\n",
                status,c->Scan.station_sent,c->Scan.guard_ok,c->Scan.bme_restored);
            if(status || !c->Scan.station_sent)return STATUS_IO_DEVICE_ERROR;
#endif
        }

    }
    c->Ready=TRUE;
    c->Initialized=TRUE;
#ifdef BKY_WIFICX
    BkyWifiCxResume(device);
#endif
    LOG("native Windows PCIe ready; HCC-DMA=%u; station control and data service available\n",c->DmaReady);
    return STATUS_SUCCESS;
}
NTSTATUS D0Exit(WDFDEVICE device,WDF_POWER_DEVICE_STATE next) {
    BKY_WIFI_CONTEXT *c=GetWifi(device);c->Retained=FALSE;
#ifdef BKY_WIFICX
    NTSTATUS quiesced=BkyWifiCxFlush(device);
    if(NT_SUCCESS(quiesced) && c->Ready)c->Retained=TRUE;
    LOG("D0 station quiesce=%08x retained-candidate=%u\n",quiesced,c->Retained);
#else
    c->Retained=c->Ready;
#endif
    c->Ready=FALSE;
    if(c->DmaReady) {
        struct bky_hcc_io hcc={{c,Read,Write,Delay},Sync};
        if(bky_wifi_dma_stop(&hcc,&c->Scan))return STATUS_IO_DEVICE_ERROR;
        unsigned ep=Read(c,0xf8400004),rc=Read(c,0xf8000004);
        if(ep!=~0u)Write(c,0xf8400004,(ep&0xffff)&~4u);
        if(rc!=~0u)Write(c,0xf8000004,(rc&0xffff)&~4u);
    }
    LOG("D0Exit next=%u; retained=%u, complete platform power-loss resume is not advertised\n",next,c->Retained);
    return STATUS_SUCCESS;
}
NTSTATUS AddDevice(WDFDRIVER driver,PWDFDEVICE_INIT init) {
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;WDF_OBJECT_ATTRIBUTES attributes;WDFDEVICE device;(void)driver;
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
#ifdef BKY_WIFICX
    NTSTATUS status=BkyWifiCxInit(init);if(!NT_SUCCESS(status))return status;
#endif
    pnp.EvtDevicePrepareHardware=Prepare;pnp.EvtDeviceReleaseHardware=Release;
    pnp.EvtDeviceD0Entry=D0Entry;pnp.EvtDeviceD0Exit=D0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(init,&pnp);
#ifndef BKY_WIFICX
    WdfDeviceInitSetDeviceType(init,FILE_DEVICE_UNKNOWN);
#endif
    /* NetDeviceInitConfig owns DeviceType for a NetAdapterCx device. */
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes,BKY_WIFI_CONTEXT);
#ifdef BKY_WIFICX
    /* Class extensions cannot inherit device-wide automatic queue locking.
     * WiFiCx owns its queues; our command worker has its own spin lock and
     * runs at PASSIVE_LEVEL. KMDF PnP/power callbacks remain passive. */
    attributes.SynchronizationScope=WdfSynchronizationScopeNone;
#else
    attributes.ExecutionLevel=WdfExecutionLevelPassive;attributes.SynchronizationScope=WdfSynchronizationScopeDevice;
#endif
    NTSTATUS created=WdfDeviceCreate(&init,&attributes,&device);
#ifdef BKY_WIFICX
    if(NT_SUCCESS(created))created=BkyWifiCxInitialize(device);
#endif
    return created;
}
NTSTATUS DriverEntry(PDRIVER_OBJECT object,PUNICODE_STRING registry) {
    WDF_DRIVER_CONFIG config;WDF_DRIVER_CONFIG_INIT(&config,AddDevice);
    LOG("DriverEntry v143 bounded TX batch and guard before publication\n");
    return WdfDriverCreate(object,registry,WDF_NO_OBJECT_ATTRIBUTES,&config,WDF_NO_HANDLE);
}
