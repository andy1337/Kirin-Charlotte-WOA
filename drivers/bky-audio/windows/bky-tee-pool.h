/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_WINDOWS_TEE_POOL_H
#define BKY_WINDOWS_TEE_POOL_H
#include "bky-tee-memory.h"
#include "../itrustee-call.h"

/* Internal platform callbacks, not user-provided assertions. Validate must
 * pin registration/reset generation, physical identity and the mapping's
 * cache contract across each externally serialized operation. */
typedef BOOLEAN (*BKY_TEE_VALIDATE_POOL)(PVOID Owner,ULONGLONG Generation,
    PHYSICAL_ADDRESS PoolPhysical,SIZE_T Bytes);
typedef BOOLEAN (*BKY_TEE_CONDUIT_IDLE)(PVOID Owner);
/* Sync must be bounded, nonpageable and infallible after successful binding.
 * ToSecure=TRUE publishes CPU writes to the secure consumer; FALSE acquires
 * secure writes before CPU reads. On a proven coherent mapping it may be a
 * platform barrier. Otherwise implement the platform-approved cache protocol;
 * a bare KeMemoryBarrier is NOT automatically an adequate implementation.
 * Mapping/cache/reset lifetime is pinned by the owner while this executes. */
typedef VOID (*BKY_TEE_SYNC_POOL)(PVOID Owner,PVOID Address,SIZE_T Bytes,
    BOOLEAN ToSecure);

typedef struct _BKY_TEE_POOL_OWNER {
    PBKY_TEE_PAGES Pages;
    PVOID PlatformOwner;
    BKY_TEE_VALIDATE_POOL Validate;
    BKY_TEE_CONDUIT_IDLE ConduitIdle;
    BKY_TEE_SYNC_POOL Sync;
    ULONGLONG Generation;
    BOOLEAN Bound;
} BKY_TEE_POOL_OWNER, *PBKY_TEE_POOL_OWNER;

/* Bind completed registration of a fresh OS-owned allocation, never physical
 * RAM guessed from DT. No zeroing, registration or DSP access occurs here.
 * All owner operations externally serialized at PASSIVE_LEVEL. The returned
 * callbacks borrow Owner/Pages; both must outlive all calls/leases. */
NTSTATUS BkyTeePoolBindOwned(_Inout_ PBKY_TEE_POOL_OWNER Owner,
    _In_ PBKY_TEE_PAGES Pages,_In_ ULONGLONG Generation,
    _In_ PVOID PlatformOwner,_In_ BKY_TEE_VALIDATE_POOL Validate,
    _In_ BKY_TEE_CONDUIT_IDLE ConduitIdle,_In_ BKY_TEE_SYNC_POOL Sync,
    _Out_ struct bky_tee_memory_ops *MemoryOps,
    _Out_ struct bky_tee_call_io *CallIo);
#endif
