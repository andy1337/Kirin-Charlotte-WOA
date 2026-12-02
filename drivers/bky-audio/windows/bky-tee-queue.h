/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_WINDOWS_TEE_QUEUE_H
#define BKY_WINDOWS_TEE_QUEUE_H
#include "bky-tee-memory.h"
#include "../itrustee-queue.h"

/* Platform proof callback, nonpaged and callable through DISPATCH_LEVEL.
 * It must pin an accepted secure registration, identity, cache contract and
 * generation for the externally serialized operation. It must never issue
 * SMC or wait while the cross-world shared lock is held. */
typedef BOOLEAN (*BKY_TEE_VALIDATE_QUEUE)(PVOID Owner,
    ULONGLONG Generation,PHYSICAL_ADDRESS CommandPhysical);
typedef struct _BKY_TEE_QUEUE_OWNER {
    PBKY_TEE_PAGES Pages;
    PVOID PlatformOwner;
    BKY_TEE_VALIDATE_QUEUE Validate;
    ULONGLONG Generation;
    ULONGLONG Tickets;
    KIRQL LockIrql;
    BOOLEAN LockHeld;
    struct bky_tee_queue Queue;
} BKY_TEE_QUEUE_OWNER, *PBKY_TEE_QUEUE_OWNER;

/* Only fresh, nonpaged owner storage with stable page lifetime. These native
 * callbacks perform real atomic operations on an OS-owned page, but are NOT
 * invoked from diagnostic PnP/D0. Binding itself never initializes, erases or
 * registers the shared command page. A RegistrationAttempted flag alone is
 * insufficient; Validate must prove completed registration/current ownership.
 * A new owner descriptor cannot discard old tickets while callbacks survive. */
NTSTATUS BkyTeeQueueBindOwned(_Inout_ PBKY_TEE_QUEUE_OWNER Owner,
    _In_ PBKY_TEE_PAGES Pages,_In_ ULONGLONG Generation,
    _In_ PVOID PlatformOwner,_In_ BKY_TEE_VALIDATE_QUEUE Validate);
#endif
