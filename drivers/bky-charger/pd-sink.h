/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_PD_SINK_H
#define BKY_PD_SINK_H
#include "hi6526-tcpc.h"
#include "adapter-pd-ufcs.h"
/* Fixed-PDO sink policy for the board's actual 5V/2A,9V/2A PDOs, not a
 * source/dual-role/PPS implementation. The platform dispatches only GoodCRC-
 * checked SOP messages from its sole TCPC owner. A send callback returning
 * positive means hardware TX_SUCCESS, not just FIFO enqueue. It services
 * protection/watchdog during bounded waits and never runs under an ISR lock. */
struct bky_pd_sink_io {
    void *context;
    int (*send)(void *,const struct bky_pd_message *);
    int (*stop_charge)(void *); /* verified off before every voltage transition */
};
enum bky_pd_sink_state {BKY_PD_OFF,BKY_PD_WAIT_CAPS,BKY_PD_WAIT_ACCEPT,
    BKY_PD_WAIT_POWER,BKY_PD_MEASURE_POWER,BKY_PD_READY,BKY_PD_FAILED};
enum bky_pd_sink_reason {BKY_PD_PROGRESS,BKY_PD_CONTRACT,BKY_PD_RESPONSE_TIMEOUT,
    BKY_PD_LINK,BKY_PD_REJECTED,BKY_PD_NO_MATCH,BKY_PD_MEASUREMENT,
    BKY_PD_STOP_FAILED,BKY_PD_TRANSPORT,BKY_PD_PROTOCOL};
struct bky_pd_sink {
    struct bky_pd_request request;
    uint64_t entered_us,last_us;
    uint32_t max_mv,max_ma,max_mw,received,sent,duplicates;
    enum bky_pd_sink_state state;
    enum bky_pd_sink_reason reason;
    uint8_t revision,tx_id,rx_id,rx_valid,contract_valid;
};
struct bky_pd_sink_sample {
    uint64_t now_us,measured_us;
    uint32_t vbus_mv;
    uint8_t attached,safe; /* independently fresh NTC, source and chip protection */
};
int bky_pd_sink_start(struct bky_pd_sink *,const struct bky_pd_sink_io *,
    uint64_t now_us,unsigned max_mv,unsigned max_ma,unsigned max_mw);
/* msg may be NULL for deadlines/measurement. Contract is valid only after
 * ACCEPT -> PS_RDY -> fresh measured VBUS. Every failure withdraws it first. */
int bky_pd_sink_step(struct bky_pd_sink *,const struct bky_pd_sink_io *,
    const struct bky_pd_sink_sample *,const struct bky_pd_message *msg);
int bky_pd_sink_stop(struct bky_pd_sink *,const struct bky_pd_sink_io *);
#endif
