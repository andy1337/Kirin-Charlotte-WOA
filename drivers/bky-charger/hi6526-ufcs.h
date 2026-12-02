/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_UFCS_H
#define BKY_HI6526_UFCS_H
#include "hi6526-accp.h"
/* Uses the same bounded, serialized positive-success HAL as ACCP. Caller
 * grants exclusive protocol/USB data-pin ownership across ALL operations.
 * GPIO worker must use this owner, never race a second status-clear path. */
enum bky_ufcs_result {BKY_UFCS_OK,BKY_UFCS_ARGUMENT,BKY_UFCS_OWNER,BKY_UFCS_IO,
    BKY_UFCS_CANCELLED,BKY_UFCS_TIMEOUT,BKY_UFCS_VERIFY,BKY_UFCS_HANDSHAKE,
    BKY_UFCS_LINK_FAULT,BKY_UFCS_RX_INVALID,BKY_UFCS_NOT_READY,BKY_UFCS_CLEANUP};
struct bky_ufcs {
    uint64_t start_us,deadline_us;
    unsigned reads,writes,received,transmitted;
    uint8_t owned,ready,off_verified,rx_request,tx_may_have_reached;
    uint8_t saved[12],saved_count,irq[2],package_status;
    enum bky_ufcs_result result;
};
enum bky_ufcs_result bky_ufcs_detect(struct bky_ufcs *,const struct bky_accp_io *);
/* Wire length <=64 on V510 (hardware generates the extra CRC byte).
 * Never automatically retries an ambiguous transmission. */
enum bky_ufcs_result bky_ufcs_transmit(struct bky_ufcs *,const struct bky_accp_io *,const uint8_t *,size_t);
enum bky_ufcs_result bky_ufcs_receive(struct bky_ufcs *,const struct bky_accp_io *,uint8_t *,size_t,size_t *);
/* No frame yet is NOT_READY without invalidating a healthy owned link. */
enum bky_ufcs_result bky_ufcs_try_receive(struct bky_ufcs *,const struct bky_accp_io *,uint8_t *,size_t,size_t *);
enum bky_ufcs_result bky_ufcs_cable_reset(struct bky_ufcs *,const struct bky_accp_io *);
enum bky_ufcs_result bky_ufcs_release(struct bky_ufcs *,const struct bky_accp_io *);
#endif
