/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_WINDOWS_TEE_PUMP_H
#define BKY_WINDOWS_TEE_PUMP_H
#include <ntddk.h>

#define BKY_TEE_PUMP_MAX_LOCAL_RESCHEDULE 64u
#define BKY_TEE_PUMP_SIGNATURE ((ULONG)0x504b5942u)

typedef NTSTATUS (*BKY_TEE_PUMP_DRAIN)(_In_opt_ PVOID Context,
    _Out_ PBOOLEAN Reschedule);

typedef enum _BKY_TEE_PUMP_STATE {
    BkyTeePumpUninitialized = 0,
    BkyTeePumpInitialized,
    BkyTeePumpStarting,
    BkyTeePumpRunning,
    BkyTeePumpStopping,
    BkyTeePumpQuarantined
} BKY_TEE_PUMP_STATE;

typedef struct _BKY_TEE_PUMP {
    ULONG Signature;
    KSPIN_LOCK Lock;
    KEVENT KickEvent;
    HANDLE ThreadHandle;
    HANDLE ThreadId;
    PKTHREAD WorkerThread;
    PVOID Context;
    BKY_TEE_PUMP_DRAIN Drain;
    /* Local diagnostics only. Read under Lock or after successful Stop. */
    ULONGLONG PendingKicks;
    ULONGLONG AcceptedKicks;
    ULONGLONG ClaimedKicks;
    ULONGLONG DroppedKicks;
    ULONGLONG DroppedReschedules;
    NTSTATUS LastDrainStatus;
    NTSTATUS LastWaitStatus;
    NTSTATUS LastStopStatus;
    BKY_TEE_PUMP_STATE State;
    BOOLEAN Pending;
    BOOLEAN LocalReschedule;
    BOOLEAN StopRequested;
    BOOLEAN CallbackActive;
    BOOLEAN JoinActive;
} BKY_TEE_PUMP, *PBKY_TEE_PUMP;

/* INTERNAL API, no hardware/IRQ/conduit/pages or secure cancellation.
 * Initialize exactly once on fresh ZEROED nonpaged storage, externally exclusive.
 * Reinitialization is rejected, including while live. Start/Stop PASSIVE only;
 * concurrent lifecycle operations may return DEVICE_BUSY (retry externally).
 * Start after successful Stop or create failure is allowed, without reinitialize.
 *
 * Queue is a coalesced hint, callable <=DISPATCH_LEVEL, NOT ISR/DIRQL. Drain runs
 * at PASSIVE on a distinct system thread, outside admission lock, independently
 * of any authentication waiter. It must be bounded, recheck its actual queue,
 * set Reschedule for remaining work, and not retain Pump-owned pointers. Error
 * NTSTATUS is recorded; Reschedule remains authoritative even on error. Local
 * rescheduling yields after a bounded burst but never silently discards work.
 *
 * Stop closes admission, prioritizes exit over further drains, and may discard
 * accepted-but-unclaimed hints (DroppedKicks) and local reschedule hints
 * (DroppedReschedules). ClaimedKicks means a callback was entered, NOT secure
 * completion. None of these diagnostics proves secure cancellation/completion.
 * Self-stop is rejected using thread identity. Stop joins nonalertably with NO
 * timeout then closes the OBJ_KERNEL_HANDLE. A hung callback can hang Stop.
 * Any wait/close result other than exact STATUS_SUCCESS retains handle/context,
 * leaves Quarantined state and allows a later Stop retry; never unload/free then.
 * Duplicate Stop/Stop-before-Start are successful no-ops when no handle exists.
 *
 * Caller must provide persistent nonpaged Pump, callback/code and context until
 * successful Stop, PLUS external lifetime/rundown for ALL Queue callers. Closing
 * admission/Stop is not a reference acquisition protocol: a late Queue must not
 * dereference freed storage. Before reuse/free/unload, disable the external
 * producer and wait its callers out. No spinlock makes a stale pointer safe.
 * Never zero/copy/reconfigure a live or quarantined object. Successful local Stop
 * alone does not authorize releasing any secure-owned memory or pending command.
 */
NTSTATUS BkyTeePumpInitialize(_Inout_ PBKY_TEE_PUMP Pump);
NTSTATUS BkyTeePumpStart(_Inout_ PBKY_TEE_PUMP Pump,
    _In_opt_ PVOID Context,_In_ BKY_TEE_PUMP_DRAIN Drain);
NTSTATUS BkyTeePumpQueue(_Inout_ PBKY_TEE_PUMP Pump);
NTSTATUS BkyTeePumpStop(_Inout_ PBKY_TEE_PUMP Pump);
#endif
