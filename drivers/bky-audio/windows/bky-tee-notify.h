/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_WINDOWS_TEE_NOTIFY_H
#define BKY_WINDOWS_TEE_NOTIFY_H
#include "bky-tee-pool.h"
#include "bky-tee-events.h"
#include "../itrustee-notify.h"

/* All callbacks nonpaged, serialized at PASSIVE worker level. Validate must
 * prove NOTIFY_MEMORY registration succeeded, stable allocation and approved
 * cache/atomic-access semantics. No fabricated generation, UID or ready flag. */
typedef BOOLEAN (*BKY_TEE_VALIDATE_NOTIFY)(PVOID Owner,ULONGLONG Generation,
    PHYSICAL_ADDRESS Physical,SIZE_T Bytes);
typedef int (*BKY_TEE_OTHER_NOTIFY)(PVOID Owner,
    const struct bky_tee_notify_event *Event);
typedef int (*BKY_TEE_FIQ_LOSS)(PVOID Owner,ULONGLONG Target);
typedef struct _BKY_TEE_NOTIFY_OWNER {
    PBKY_TEE_PAGES Pages;
    PBKY_TEE_EVENTS Events;
    PVOID PlatformOwner;
    BKY_TEE_VALIDATE_NOTIFY Validate;
    BKY_TEE_SYNC_POOL Sync;
    BKY_TEE_OTHER_NOTIFY Other;
    BKY_TEE_FIQ_LOSS FiqLoss;
    ULONGLONG Generation;
    /* Local lifecycle markers, never evidence of secure registration. */
    BOOLEAN Initialized;
    BOOLEAN Faulted;
    BOOLEAN Bound;
    struct bky_tee_notify Notify;
} BKY_TEE_NOTIFY_OWNER,*PBKY_TEE_NOTIFY_OWNER;

/* Native access to the independent OS notification page. No IRQ acquisition,
 * page reset, secure registration, PnP/D0 or polling timer occurs here.
 * Owner must be zero-initialized before its first bind. Initialized is sticky
 * once a bind is attempted after resource validation; live or faulted owners
 * cannot be rebound. Bind and drain require external consumer serialization.
 * Owner, pages, registry and platform lifetime are externally pinned across
 * drain/callback/event processing, including local fault invalidation. Faults
 * do not unregister secure memory or prove producer/worker/waiter quiescence.
 * No owner reset/reuse is permitted without that external quiescence proof.
 * Real IRQ (vendor SPI322/GSI354) must enqueue this owner worker later. */
NTSTATUS BkyTeeNotifyBindOwned(_Inout_ PBKY_TEE_NOTIFY_OWNER Owner,
    _In_ PBKY_TEE_PAGES Pages,_In_ PBKY_TEE_EVENTS Events,
    _In_ ULONGLONG Generation,_In_ PVOID PlatformOwner,
    _In_ BKY_TEE_VALIDATE_NOTIFY Validate,_In_ BKY_TEE_SYNC_POOL Sync,
    _In_ BKY_TEE_OTHER_NOTIFY Other,_In_ BKY_TEE_FIQ_LOSS FiqLoss);
/* Bounded worker drain. Wakeup notifications go to the matching pending
 * thread's synchronization event. Other types require the platform's real
 * timer/affinity/shadow handlers; missing/failed handlers fault this owner.
 * Unknown loss bits remain set, and receive no invented success ACK. Current
 * loss and decoder/callback faults invalidate local waiters and stick. This
 * never resets the secure page: already-consumed callback failures cannot be
 * replayed, and subsequent faulted drains do not access/consume the page. */
NTSTATUS BkyTeeNotifyWorkerDrain(_Inout_ PBKY_TEE_NOTIFY_OWNER Owner,
    _In_ SIZE_T Budget,_Out_ struct bky_tee_notify_result *Result);
#endif
