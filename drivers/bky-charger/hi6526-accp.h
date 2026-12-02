/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_ACCP_H
#define BKY_HI6526_ACCP_H
#include <stddef.h>
#include <stdint.h>

/* Native HI6526 ACCP wire engine shared by FCP and SCP. This portable unit
 * has no platform mapping or automatic activation. Its caller must own the
 * USB data pins/protocol selection and provide the common safety supervisor.
 * Never call from an ISR or while holding a lock acquired by service(). */
struct bky_accp_io {
    void *context;
    int (*acquire)(void *);
    void (*release)(void *);
    int (*read)(void *,uint16_t,uint8_t *);
    int (*write)(void *,uint16_t,uint8_t);
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *,unsigned);
    int (*service)(void *); /* fresh source/protection/NTC/deadline; no recursive lock */
};
enum bky_accp_result {
    BKY_ACCP_OK,BKY_ACCP_ARGUMENT,BKY_ACCP_OWNER,BKY_ACCP_IO,
    BKY_ACCP_CANCELLED,BKY_ACCP_TIMEOUT,BKY_ACCP_NACK,
    BKY_ACCP_CHECKSUM,BKY_ACCP_HANDSHAKE,BKY_ACCP_VERIFY,
    BKY_ACCP_WRITE_UNCERTAIN,BKY_ACCP_NOT_READY
};
struct bky_accp {
    uint64_t deadline_us;
    uint32_t reads,writes,restarts,commands;
    uint16_t last_register;
    uint8_t last_value,isr[4],owned,ready,off_verified,write_may_have_reached;
    enum bky_accp_result result;
};
/* Native status decision: 0 complete, 1 pending, -1 transfer failure.
 * Contradictory completion+NACK/error is rejected, even though the vendor's
 * first success branch can accept it. No charger protection flags are cleared. */
int bky_accp_judge(uint8_t,uint8_t,uint8_t,uint8_t);
enum bky_accp_result bky_accp_detect(struct bky_accp *,const struct bky_accp_io *);
/* Failed detect/transfer can still own a partly configured engine. Caller
 * must stop charging and release/verify it; a failure is never safe-off proof. */
enum bky_accp_result bky_accp_read(struct bky_accp *,const struct bky_accp_io *,
    unsigned adapter_register,uint8_t *,size_t);
/* One non-writing 0x7e adapter-type probe. A clean protocol NACK is returned
 * separately only after verified idle/attached status and owned W1C cleanup;
 * the link stays ready for the native legacy 0x80/0x81 fallback. I/O failures,
 * ambiguous completion and other faults still invalidate it. */
enum bky_accp_result bky_accp_probe_type(struct bky_accp *,const struct bky_accp_io *,uint8_t *);
/* Writes are not blindly replayed after a lost completion. The higher-level
 * FCP/SCP operation must verify readback and measured voltage before retrying. */
enum bky_accp_result bky_accp_write(struct bky_accp *,const struct bky_accp_io *,
    unsigned adapter_register,const uint8_t *,size_t);
enum bky_accp_result bky_accp_release(struct bky_accp *,const struct bky_accp_io *);
#endif
