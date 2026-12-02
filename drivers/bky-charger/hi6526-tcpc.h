/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_TCPC_H
#define BKY_HI6526_TCPC_H
#include <stddef.h>
#include <stdint.h>
/* Native hisi-tcpc.c burst framing. The platform owns the TCPC policy engine,
 * CC pins and shared interrupt before calling. Each callback is an atomic
 * page-select + burst transaction under the common I2C6 bus lock; >0=success.
 * Polling is supported without masking protection or claiming a second IRQ. */
struct bky_tcpc_io {
    void *context;
    int (*read)(void *,uint16_t,uint8_t *,size_t);
    int (*write)(void *,uint16_t,const uint8_t *,size_t);
    uint64_t (*now_us)(void *);
    int (*service)(void *);
};
enum bky_tcpc_result {BKY_TCPC_OK,BKY_TCPC_ARGUMENT,BKY_TCPC_IO,BKY_TCPC_CANCELLED,
    BKY_TCPC_NOT_READY,BKY_TCPC_DETACHED,BKY_TCPC_FAULT,BKY_TCPC_OVERFLOW,
    BKY_TCPC_HARD_RESET,BKY_TCPC_TX_FAILED,BKY_TCPC_TX_DISCARDED,
    BKY_TCPC_TX_TIMEOUT,BKY_TCPC_VERIFY,BKY_TCPC_FRAME};
struct bky_pd_message {uint32_t object[7];uint16_t header;uint8_t count;};
struct bky_tcpc {
    uint64_t tx_started_us;
    uint32_t reads,writes,received,transmitted;
    uint16_t alert,alert_mask;
    uint8_t cc,power,fault,saved_header,saved_rx,saved_valid;
    uint8_t owned,ready,tx_pending,rx_pending,restored,tx_uncertain;
    enum bky_tcpc_result result;
};
enum bky_tcpc_result bky_tcpc_start(struct bky_tcpc *,const struct bky_tcpc_io *);
enum bky_tcpc_result bky_tcpc_poll(struct bky_tcpc *,const struct bky_tcpc_io *);
enum bky_tcpc_result bky_tcpc_receive(struct bky_tcpc *,const struct bky_tcpc_io *,struct bky_pd_message *);
enum bky_tcpc_result bky_tcpc_transmit(struct bky_tcpc *,const struct bky_tcpc_io *,const struct bky_pd_message *);
/* Restore only RX/header settings this module owns. This is NOT proof of
 * charge-off or source voltage rollback; the power supervisor supplies that. */
enum bky_tcpc_result bky_tcpc_release(struct bky_tcpc *,const struct bky_tcpc_io *);
#endif
