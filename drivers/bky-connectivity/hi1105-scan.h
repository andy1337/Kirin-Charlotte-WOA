/* SPDX-License-Identifier: GPL-2.0-only
 * MP13/MP15 hd_event_scan.h wire layout, independently verified536 bytes.
 * No host callback/pointer is sent to firmware.
 */
#ifndef BKY_HI1105_SCAN_H
#define BKY_HI1105_SCAN_H
struct bky_wifi_scan_request {
    unsigned flag,pad;
    unsigned char bss_type,scan_type,bssid_count,ssid_count;
    unsigned char source[6],listen_channel,max_visits,bssids[2][6],ssids[8][36];
    unsigned char probe_count,flags,abort_scan,random_scan,return_home,interval;
    unsigned short home_ms;
    struct {unsigned char number,band,width,index;} channels[43];
    unsigned char channel_count,probe_delay;unsigned short dwell_ms;
    unsigned char mode,reserved,function,vap;
    unsigned long long cookie;
    unsigned char neighbor,transition,padding[6];unsigned long long callback;
};
typedef char bky_wifi_scan_native_size[(sizeof(struct bky_wifi_scan_request)==536)?1:-1];
#endif
