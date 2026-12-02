/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_WINDOWS_TEE_SCHEDULER_H
#define BKY_WINDOWS_TEE_SCHEDULER_H
#include "bky-tee-events.h"
#include "../hifi-sec-auth-provider.h"

typedef struct _BKY_TEE_SCHEDULER {
    PBKY_TEE_EVENTS Events;
    void *OriginalContext;
    int (*OwnerCurrent)(void *,uint64_t);
    int (*Read)(void *,uint64_t,void *,size_t,size_t *);
    BKY_TEE_EVENT_TOKEN Token;
    BKY_TEE_EVENT_KEY Key;
    ULONGLONG Generation;
    ULONGLONG LastSequence;
    ULONG Thread;
    ULONG TimeoutMilliseconds;
    NTSTATUS LastStatus;
    BOOLEAN Configured;
    BOOLEAN Active;
    BOOLEAN CallbackActive;
} BKY_TEE_SCHEDULER, *PBKY_TEE_SCHEDULER;

/* Internal, persistent NONPAGED storage, not a stack callback context or IOCTL.
 * Scheduler starts zero-initialized and fresh (or externally proven quiescent).
 * One provider and one active registration only. Caller externally serializes
 * configuration, provider use, registry lifetime, and all callbacks at PASSIVE.
 * Guard fields reject recursion, NOT concurrent access. Never zero/reconfigure
 * a live/quarantined object to retry. Events and original callbacks/context must
 * outlive the provider, all waits, pending secure work and IRQ/worker teardown.
 *
 * Patches Config's single context plus owner/read/register/wait/unregister.
 * Forwards original owner/read context; Config.io is preserved byte-for-byte.
 * Configure does not initialize/reset/invalidate the registry or validate/mint
 * platform trust. Original owner_current remains the authoritative validator.
 * TimeoutMilliseconds is 1..15000 per wait, not an overall cancellation budget.
 *
 * A successful wait returns the registry's recorded LOCAL key, not a sequence
 * observed in a native thread-only notification and not proof of authenticity
 * or completion. Wake is a hint: exchange MUST recheck the command queue. A late
 * notification for a previous registration on the same thread is ambiguous;
 * ticket/sequence/generation checks cannot resolve it. External secure/IRQ/
 * worker quiescence is required before unsafe reuse. No cancel/reset/free,
 * implicit close, platform owner, IRQ/thread/conduit, or availability is added.
 * Detach remains possible after owner invalidation; busy/error preserves Token
 * and Active for externally serialized cleanup, never releases secure leases. */
NTSTATUS BkyTeeSchedulerConfigure(_Inout_ PBKY_TEE_SCHEDULER Scheduler,
    _Inout_ PBKY_TEE_EVENTS Events,
    _Inout_ struct bky_sec_auth_provider_config *Config,
    _In_ ULONG TimeoutMilliseconds);
#endif
