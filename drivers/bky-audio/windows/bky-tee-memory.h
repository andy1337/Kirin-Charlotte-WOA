/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_WINDOWS_TEE_MEMORY_H
#define BKY_WINDOWS_TEE_MEMORY_H
#include <ntddk.h>
#include "../itrustee-memory.h"

/* Internal platform storage only, allocated in nonpaged driver-owned memory.
 * Initialize at PASSIVE_LEVEL before any callback can see this object. No IOCTL
 * exposes these addresses; do NOT allocate it on the kernel stack. */
typedef struct _BKY_TEE_PAGES {
    FAST_MUTEX Mutex;
    PVOID CommandPage;
    PVOID RegistrationOperation;
    PVOID Pool;
    PVOID NotificationPage;
    PHYSICAL_ADDRESS CommandPhysical;
    PHYSICAL_ADDRESS OperationPhysical;
    PHYSICAL_ADDRESS PoolPhysical;
    PHYSICAL_ADDRESS NotificationPhysical;
    BOOLEAN Initialized;
    BOOLEAN RegistrationAttempted;
} BKY_TEE_PAGES, *PBKY_TEE_PAGES;

/* Native allocation only. Four independent OS-owned contiguous allocations:
 * queue page, bootstrap operation page, 4MiB pool, notification page. Uses cached normal memory
 * like vendor, but cache maintenance/handoff MUST be implemented before TEE
 * sees any pointer. This module does NOT establish that coherency contract. */
NTSTATUS BkyTeePagesInitialize(_Inout_ PBKY_TEE_PAGES Pages);
NTSTATUS BkyTeePagesAllocateLocal(_Inout_ PBKY_TEE_PAGES Pages);
/* Call BEFORE any secure registration call that can retain any allocation.
 * Sticky: after this, DisposeLocal refuses free even if registration fails or
 * times out. A future validated secure-unregister/reset implementation is
 * required to dispose those pages; never free on driver stop unconditionally. */
NTSTATUS BkyTeePagesMarkRegistrationAttempt(_Inout_ PBKY_TEE_PAGES Pages);
NTSTATUS BkyTeePagesDisposeLocal(_Inout_ PBKY_TEE_PAGES Pages);
#endif
