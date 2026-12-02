/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_WINDOWS_TEE_EVENTS_H
#define BKY_WINDOWS_TEE_EVENTS_H
#include <ntddk.h>
#define BKY_TEE_EVENT_SLOTS 18u

typedef struct _BKY_TEE_EVENT_TOKEN {
    ULONGLONG Generation;
    ULONGLONG Ticket;
    ULONG Thread;
    ULONG Slot;
} BKY_TEE_EVENT_TOKEN, *PBKY_TEE_EVENT_TOKEN;
/* LOCAL registration identity, not data supplied/authenticated by a native
 * thread-only notification. A wake is only a hint to recheck the command queue. */
typedef struct _BKY_TEE_EVENT_KEY {
    ULONGLONG Generation;
    ULONGLONG Sequence;
    ULONG Thread;
} BKY_TEE_EVENT_KEY, *PBKY_TEE_EVENT_KEY;
typedef struct _BKY_TEE_PENDING_EVENT {
    KEVENT Event;
    BKY_TEE_EVENT_KEY Key;
    ULONG Thread;
    ULONGLONG Ticket;
    BOOLEAN Active;
    BOOLEAN Waiting;
} BKY_TEE_PENDING_EVENT;
typedef struct _BKY_TEE_EVENTS {
    KSPIN_LOCK Lock;
    BKY_TEE_PENDING_EVENT Entries[BKY_TEE_EVENT_SLOTS];
    ULONGLONG Generation;
    ULONGLONG *OwnerLifetimeTickets;
    BOOLEAN Online;
} BKY_TEE_EVENTS, *PBKY_TEE_EVENTS;

/* Internal nonpaged platform owner object; not stack storage or user IOCTL.
 * Init fresh/quiesced object at PASSIVE, preserve ticket source across reinit.
 * The registration token must remain until waiter stopped; do not reuse an
 * entry while a thread is blocked on it. IRQ/work teardown must drain before
 * disposing this object. These events do not authenticate DSP/TEE readiness. */
NTSTATUS BkyTeeEventsInitialize(_Inout_ PBKY_TEE_EVENTS Events,
    _In_ ULONGLONG Generation,_Inout_ ULONGLONG *OwnerLifetimeTickets);
NTSTATUS BkyTeeEventRegister(_Inout_ PBKY_TEE_EVENTS Events,
    _In_ ULONG Thread,_Out_ PBKY_TEE_EVENT_TOKEN Token);
/* Called after real TEE notification decode, serialized with a pinned reset
 * generation. Raw vendor thread ID is not an authentication/session token.
 * Multiple requests on the same thread are refused until the first completes. */
NTSTATUS BkyTeeEventSignalThread(_Inout_ PBKY_TEE_EVENTS Events,
    _In_ ULONGLONG Generation,_In_ ULONG Thread);
NTSTATUS BkyTeeEventsBroadcast(_Inout_ PBKY_TEE_EVENTS Events,
    _In_ ULONGLONG Generation);
/* PASSIVE worker wait. Bounded relative interval in 100ns units. Timeout is
 * STATUS_TIMEOUT, NEVER completion/cancellation; queue/pool leases stay live.
 * Signal is sticky across signal-before-wait and atomically cleared on return.
 * Caller rechecks actual command queue before/after wait to avoid lost IRQs. */
NTSTATUS BkyTeeEventWait(_Inout_ PBKY_TEE_EVENTS Events,
    _In_ BKY_TEE_EVENT_TOKEN Token,_In_ ULONG TimeoutMilliseconds);
/* Key is recorded under the registry lock BEFORE Active is published. A
 * successful wait returns that recorded LOCAL key; timeout/error leave output
 * untouched. Sequence must be nonzero; the scheduler enforces monotonicity.
 * Thread-only late notifications cannot distinguish a previous registration
 * from a new one on the same thread. External secure/IRQ/worker quiescence is
 * mandatory before unsafe reuse, even when generation/ticket/sequence differ. */
NTSTATUS BkyTeeEventRegisterKeyed(_Inout_ PBKY_TEE_EVENTS Events,
    _In_ BKY_TEE_EVENT_KEY Key,_Out_ PBKY_TEE_EVENT_TOKEN Token);
NTSTATUS BkyTeeEventWaitKeyed(_Inout_ PBKY_TEE_EVENTS Events,
    _In_ BKY_TEE_EVENT_TOKEN Token,_In_ ULONG TimeoutMilliseconds,
    _Out_ PBKY_TEE_EVENT_KEY ObservedKey);
NTSTATUS BkyTeeEventUnregister(_Inout_ PBKY_TEE_EVENTS Events,
    _In_ BKY_TEE_EVENT_TOKEN Token);
/* Reset/owner loss: wake all waiters and mark offline. DOES NOT prove that
 * secure world released any pending command or memory. No force-dispose API. */
VOID BkyTeeEventsInvalidate(_Inout_ PBKY_TEE_EVENTS Events);
#endif
