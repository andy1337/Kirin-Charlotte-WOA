/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ITRUSTEE_NOTIFY_H
#define BKY_ITRUSTEE_NOTIFY_H
#include <stddef.h>
#include <stdint.h>
/* Active CONFIG_TA_AFFINITY=y, CPU_NUMS=8. Layout of tz_spi_notify.c,
 * not the HiIPCV230 PCM interrupt or audio shared-memory ring. */
#define BKY_TEE_NOTIFY_PAGE_BYTES 4096u
#define BKY_TEE_NOTIFY_ENTRY_BYTES 56u
#define BKY_TEE_NOTIFY_ENTRIES 72u
#define BKY_TEE_NOTIFY_META 4032u
#define BKY_TEE_NOTIFY_FILLED UINT32_C(0x80000000)
enum bky_tee_notify_type {
    BKY_TEE_NOTIFY_TIMER=1,BKY_TEE_NOTIFY_RTC,BKY_TEE_NOTIFY_WAKEUP,
    BKY_TEE_NOTIFY_SHADOW,BKY_TEE_NOTIFY_FIQSHADOW,
    BKY_TEE_NOTIFY_SHADOW_EXIT,BKY_TEE_NOTIFY_AFFINITY
};
enum bky_tee_notify_status {
    BKY_TEE_NOTIFY_OK=0,BKY_TEE_NOTIFY_ARGUMENT,BKY_TEE_NOTIFY_BUSY,
    BKY_TEE_NOTIFY_NOT_CURRENT,BKY_TEE_NOTIFY_PROTOCOL,
    BKY_TEE_NOTIFY_CALLBACK_ERROR,BKY_TEE_NOTIFY_RACE
};
struct bky_tee_notify_event {
    uint32_t type,index;
    uint8_t raw[BKY_TEE_NOTIFY_ENTRY_BYTES];
    uint32_t thread,device,session,timer_type,timer_id,timer_class,expiry;
    uint8_t uuid[16];
    uint64_t target,affinity;
};
struct bky_tee_notify_io {
    void *context;
    int (*current)(void *,uint64_t generation);
    uint32_t (*read32)(void *,uint32_t offset);
    void (*copy_from)(void *,uint32_t offset,uint8_t *out,size_t bytes);
    /* Atomic CAS of aligned entry header against producer-published value.
     * Platform owns correct cache attributes/coherency and publication order.
     * Returns actual old header. Does not initialize or reset a shared page. */
    uint32_t (*compare_exchange32)(void *,uint32_t offset,uint32_t expected,uint32_t value);
    void (*acquire)(void *);
    void (*release)(void *);
    /* Owner serializes consumer access and implements receiver stats updates.
     * Index=4032+8+{4,12,20}: receiver shadow/wakeup/affinity counters only. */
    void (*increment32)(void *,uint32_t offset);
};
struct bky_tee_notify {
    struct bky_tee_notify_io io;
    uint64_t generation;
    unsigned active;
};
struct bky_tee_notify_result {size_t consumed;unsigned reschedule;};
/* Callback runs on owner worker (not hard ISR), after entry is consumed. It
 * must route genuine wakeups/timers/affinity/shadow work, not fabricate agent
 * replies. Raw/typed event is borrowed. Failure cannot replay the same entry. */
typedef int (*bky_tee_notify_deliver)(void *,const struct bky_tee_notify_event *);
enum bky_tee_notify_status bky_tee_notify_attach(struct bky_tee_notify *,
    const struct bky_tee_notify_io *,uint64_t generation);
enum bky_tee_notify_status bky_tee_notify_drain(struct bky_tee_notify *,
    size_t budget,bky_tee_notify_deliver,void *context,struct bky_tee_notify_result *);
/* Atomically consume only the vendor-supported loss indications: WAKEUP
 * broadcast and FIQ shadow(target=0). Unknown missed bits remain set, reported
 * as PROTOCOL, so missing handlers are never hidden as successful delivery.
 * failed callback consumed the known indications and must fault its owner;
 * do not replay side effects blindly. */
struct bky_tee_notify_missed_result {uint32_t observed,consumed,unhandled;};
enum bky_tee_notify_status bky_tee_notify_missed(struct bky_tee_notify *,
    int (*broadcast_wake)(void *),int (*fiq_shadow)(void *,uint64_t target),
    void *context,struct bky_tee_notify_missed_result *);
/* No IRQ acquisition, timer callbacks, affinity changes or actual shadow
 * SMCCC workers are implemented here. Platform must handle all before enable. */
#endif
