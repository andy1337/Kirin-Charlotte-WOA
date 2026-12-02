/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_WIFI_CX_H
#define BKY_WIFI_CX_H
#include "../../bky-connectivity/hi1105-data.h"
#include "../../bky-connectivity/hi1105-station-info.h"
NTSTATUS BkyWifiCxInit(PWDFDEVICE_INIT init);
NTSTATUS BkyWifiCxInitialize(WDFDEVICE device);
NTSTATUS BkyWifiCxCapabilities(WDFDEVICE device,const unsigned char mac[6]);
NTSTATUS BkyWifiCxFlush(WDFDEVICE device);
void BkyWifiCxResume(WDFDEVICE device);
BOOLEAN BkyWifiNativeReady(WDFDEVICE device);
NTSTATUS BkyWifiNativeScan(WDFDEVICE device);
struct bky_wifi_scan_request;
NTSTATUS BkyWifiNativeScanVisit(WDFDEVICE device,const struct bky_wifi_scan_request *request,BOOLEAN append);
NTSTATUS BkyWifiNativeJoin(WDFDEVICE device,const struct bky_wifi_bss *bss,const struct bky_wifi_profile *profile,
    volatile LONG *cancelled);
NTSTATUS BkyWifiNativeDisconnect(WDFDEVICE device);
NTSTATUS BkyWifiNativeKey(WDFDEVICE device,const struct bky_wifi_key *key,BOOLEAN remove);
NTSTATUS BkyWifiNativeSetPowerSave(WDFDEVICE device,BOOLEAN enabled);
NTSTATUS BkyWifiNativeRadio(WDFDEVICE device,BOOLEAN enabled);
void BkyWifiNativeFlushBss(WDFDEVICE device);
const struct bky_wifi_link *BkyWifiNativeLink(WDFDEVICE device);
NTSTATUS BkyWifiNativeQueryInfo(WDFDEVICE device,BOOLEAN expire);
const struct bky_wifi_station_info *BkyWifiNativeInfo(WDFDEVICE device);
NTSTATUS BkyWifiNativeService(WDFDEVICE device,const struct bky_wifi_tx_frame *tx,unsigned count,
    struct bky_wifi_ethernet *rx,unsigned capacity,unsigned *received);
const struct bky_wifi_bss_cache *BkyWifiNativeBss(WDFDEVICE device);
#endif
