/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_USB_BC12_H
#define BKY_USB_BC12_H
#include <stdint.h>
#include <stddef.h>
/* Banks: actual DT misc_ctrl EFA02000 and USB20 PHY EFAB0000, 4KiB each.
 * The platform must have assigned resources, clocks/power and USB ownership.
 * acquire_usb MUST quiesce peripheral/KD/xHCI activity before returning true.
 * No operation is permitted just because the cable was unplugged. */
struct bky_bc12_io {
    void *context;
    int (*acquire_usb)(void *);
    void (*release_usb)(void *);
    int (*read)(void *,unsigned bank,unsigned offset,uint32_t *);
    int (*write)(void *,unsigned bank,unsigned offset,uint32_t);
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *,unsigned);
    int (*service)(void *);
};
enum bky_bc12_type {BKY_BC12_UNKNOWN,BKY_BC12_SDP,BKY_BC12_CDP,BKY_BC12_DCP};
enum bky_bc12_result {BKY_BC12_OK,BKY_BC12_ARGUMENT,BKY_BC12_OWNER,BKY_BC12_IO,
    BKY_BC12_TIMEOUT,BKY_BC12_CANCELLED,BKY_BC12_VERIFY,BKY_BC12_CLEANUP,BKY_BC12_STATE};
struct bky_bc12_state {
    uint64_t start_us,completed_us;
    unsigned reads,writes,dcd_samples;
    uint8_t changed,cleanup_verified,owned;
    enum bky_bc12_type type;
    enum bky_bc12_result result,primary;
    struct bky_bc12_io owner_io;
};
/* Native 900ms DCD deadline, ten consecutive low-FSVPLUS observations,
 * 2/30ms primary and secondary detection. Any missing observation is UNKNOWN.
 * Cleanup attempts checked fixed-table deassertions even after service veto. */
/* Zero-initialize before the first call. A failed PHY cleanup retains the
 * actual USB lease; no USB controller or other charger engine may reuse it.
 * Do not discard state or destroy its context while owned is set. */
enum bky_bc12_result bky_bc12_detect(struct bky_bc12_state *,const struct bky_bc12_io *);
/* Bounded retry of deassertions/readbacks under the original owner, even
 * when normal service vetoes charge. Success releases the lease but NEVER
 * promotes a failed detection to a valid charger type. */
enum bky_bc12_result bky_bc12_recover(struct bky_bc12_state *);
#endif
