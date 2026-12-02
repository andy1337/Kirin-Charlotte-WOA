/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_WINDOWS_TEE_CONDUIT_H
#define BKY_WINDOWS_TEE_CONDUIT_H
#include <ntddk.h>
#include "../itrustee-ffa.h"

/* This native call mechanism must remain unbound until an actual platform
 * owner establishes Windows/hypervisor approval, SMCCC32 support and current
 * iTrustee endpoint discovery. Not supplied by an IOCTL, registry flag, D0,
 * hardcoded endpoint 0x8001, or a caller claiming that VBS is disabled. */
typedef BOOLEAN (*BKY_TEE_VALIDATE_CONDUIT)(PVOID Owner,
    const struct bky_tee_ffa_identity *Identity);
typedef struct _BKY_TEE_CONDUIT {
    FAST_MUTEX Mutex;
    PVOID Owner;
    BKY_TEE_VALIDATE_CONDUIT Validate;
    struct bky_tee_ffa_identity Identity;
    BOOLEAN Initialized;
    BOOLEAN Bound;
    BOOLEAN Faulted;
} BKY_TEE_CONDUIT, *PBKY_TEE_CONDUIT;
NTSTATUS BkyTeeConduitInitialize(_Inout_ PBKY_TEE_CONDUIT Conduit);
NTSTATUS BkyTeeConduitBind(_Inout_ PBKY_TEE_CONDUIT Conduit,
    _In_ PVOID Owner,_In_ BKY_TEE_VALIDATE_CONDUIT Validate,
    _In_ const struct bky_tee_ffa_identity *Identity);
/* Called at PASSIVE_LEVEL by the serialized platform worker, never inside
 * shared-page lock. Mutex is try-acquired; no wait or implicit thread retry.
 * Provides a callback matching bky_tee_ffa_ops.call: zero on one completed
 * register call, nonzero if NOT executed or unsafe to continue. Raw FFA_ERROR
 * replies are decoded by the FF-A state machine, not hidden as success here.
 * A synchronous SMC cannot be time-limited by the core's budget. */
int BkyTeeConduitCall(void *Context,const uint32_t Request[8],uint32_t Response[8]);
void BkyTeeConduitInvalidate(_Inout_ PBKY_TEE_CONDUIT Conduit);
#endif
