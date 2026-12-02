/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_UFCS_ADAPTER_H
#define BKY_UFCS_ADAPTER_H
#include "adapter-pd-ufcs.h"
/* Upper UFCS exchanges over one exclusively owned link. >0 success, <0 I/O
 * failure. receive() returns0 when no packet is ready; send() must wait for
 * the hardware ACK/TX-complete. No blind retry after an uncertain send.
 * All waits call service() every millisecond (fresh NTC/protection/watchdog).
 * Platform supplies actual device info and fresh sink info, never constants
 * that impersonate authentication success or battery/temperature readings. */
struct bky_ufcs_adapter_io {
    void *context;
    int (*send)(void *,const struct bky_ufcs_packet *);
    int (*receive)(void *,struct bky_ufcs_packet *);
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *,unsigned);
    int (*service)(void *);
    int (*stop_charge)(void *);
    int (*device_info)(void *,uint8_t[8]);
    int (*sink_info)(void *,uint8_t[8]);
    int (*random)(void *,uint8_t *,size_t);
    int (*verify)(void *,const uint8_t *,size_t); /* original 33-byte transcript */
    int (*cable_reset)(void *);
};
enum bky_ufcs_adapter_result {BKY_UA_OK,BKY_UA_ARGUMENT,BKY_UA_IO,BKY_UA_CANCELLED,
    BKY_UA_TIMEOUT,BKY_UA_REFUSED,BKY_UA_RESET,BKY_UA_PROTOCOL,BKY_UA_NO_MATCH,
    BKY_UA_STOP_FAILED,BKY_UA_AUTH_UNAVAILABLE,BKY_UA_AUTH_FAILED,BKY_UA_MEASUREMENT,BKY_UA_SOURCE_FAULT};
struct bky_ufcs_adapter {
    struct bky_ufcs_capability capability[15];
    uint32_t max_current[16],requested_mv,requested_ma;
    uint64_t request_completed_us;
    uint32_t sent,received,duplicates;
    uint8_t count,tx_number,rx_number,rx_valid,authenticated,contract_valid,ready;
    enum bky_ufcs_adapter_result result;
};
int bky_ufcs_adapter_init(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *);
enum bky_ufcs_adapter_result bky_ufcs_adapter_capabilities(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *);
enum bky_ufcs_adapter_result bky_ufcs_adapter_authenticate(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *,unsigned key);
/* Caller derives the requested operating point from cable/board/thermal
 * limits. This routine verifies capability steps and requires authentication
 * when the board's direct-charge policy requests it. Stops charge before TX.
 * POWER_READY alone does not grant a contract; confirm() needs fresh ADC. */
enum bky_ufcs_adapter_result bky_ufcs_adapter_request(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *,unsigned mode,unsigned mv,unsigned ma,int require_auth);
enum bky_ufcs_adapter_result bky_ufcs_adapter_confirm(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *,uint64_t measured_us,unsigned measured_mv);
/* Native control queries: source info, device info and errors. */
enum bky_ufcs_adapter_result bky_ufcs_adapter_query(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *,unsigned control,uint8_t *,size_t);
enum bky_ufcs_adapter_result bky_ufcs_adapter_watchdog(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *,unsigned milliseconds);
/* Run throughout charging: asynchronous lower-power notifications, reset,
 * source faults and source queries cannot be left unread after negotiation. */
enum bky_ufcs_adapter_result bky_ufcs_adapter_poll(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *);
/* Original start/ACCEPT, electronic-label-address query, cable reset, END. */
enum bky_ufcs_adapter_result bky_ufcs_adapter_cable(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *,uint8_t[8]);
enum bky_ufcs_adapter_result bky_ufcs_adapter_exit(struct bky_ufcs_adapter *,const struct bky_ufcs_adapter_io *);
#endif
