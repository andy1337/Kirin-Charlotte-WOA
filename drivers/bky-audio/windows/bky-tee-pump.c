/* SPDX-License-Identifier: GPL-2.0-only */
#include <ntifs.h> /* ZwWaitForSingleObject */
#include "bky-tee-pump.h"

/* All diagnostics and admission state are protected by Lock. */
static VOID
Increment(ULONGLONG *Value)
{
    if (*Value != MAXULONGLONG)
        ++*Value;
}

static VOID
DropPending(PBKY_TEE_PUMP Pump)
{
    /* AcceptedKicks never wraps, so neither can this subset of it. */
    Pump->DroppedKicks += Pump->PendingKicks;
    Pump->PendingKicks = 0;
    Pump->Pending = FALSE;
    if (Pump->LocalReschedule)
        Increment(&Pump->DroppedReschedules);
    Pump->LocalReschedule = FALSE;
}

static VOID
BkyTeePumpThread(PVOID Parameter)
{
    PBKY_TEE_PUMP pump = (PBKY_TEE_PUMP)Parameter;
    ULONG burst = 0;
    KIRQL oldIrql;
    NTSTATUS status;

    KeAcquireSpinLock(&pump->Lock, &oldIrql);
    /* Thread object identity avoids client-ID reuse after worker termination.
     * Its storage remains pinned by the retained handle until successful join. */
    pump->WorkerThread = KeGetCurrentThread();
    KeReleaseSpinLock(&pump->Lock, oldIrql);

    for (;;) {
        BOOLEAN reschedule = FALSE;
        PVOID context;
        BKY_TEE_PUMP_DRAIN drain;

        KeAcquireSpinLock(&pump->Lock, &oldIrql);
        if (pump->StopRequested) {
            DropPending(pump);
            KeReleaseSpinLock(&pump->Lock, oldIrql);
            break;
        }
        if (!pump->Pending && !pump->LocalReschedule) {
            /* Queue sets Pending and signals under this same admission lock.
             * Never clear the event after waiting: that loses racing kicks. */
            KeClearEvent(&pump->KickEvent);
            KeReleaseSpinLock(&pump->Lock, oldIrql);
            burst = 0;
            status = KeWaitForSingleObject(&pump->KickEvent, Executive,
                KernelMode, FALSE, NULL);
            if (status != STATUS_SUCCESS) {
                KeAcquireSpinLock(&pump->Lock, &oldIrql);
                pump->LastWaitStatus = status;
                pump->StopRequested = TRUE;
                pump->State = BkyTeePumpQuarantined;
                DropPending(pump);
                KeReleaseSpinLock(&pump->Lock, oldIrql);
                break;
            }
            continue;
        }
        /* Bound consecutive local retries, not the amount of queued work.
         * Keep hints intact while yielding. Stop can close admission meanwhile.
         * This cannot interrupt an unbounded/hung drain callback. */
        if (burst == BKY_TEE_PUMP_MAX_LOCAL_RESCHEDULE) {
            LARGE_INTEGER interval;
            KeReleaseSpinLock(&pump->Lock, oldIrql);
            interval.QuadPart = -10000; /* 1 ms, no spinning at PASSIVE. */
            (VOID)KeDelayExecutionThread(KernelMode, FALSE, &interval);
            burst = 0;
            continue;
        }
        pump->ClaimedKicks += pump->PendingKicks;
        pump->PendingKicks = 0;
        pump->Pending = FALSE;
        pump->LocalReschedule = FALSE;
        pump->CallbackActive = TRUE;
        context = pump->Context;
        drain = pump->Drain;
        KeReleaseSpinLock(&pump->Lock, oldIrql);

        /* Actual queue belongs to the callback, not to the synchronization event.
         * Callback may itself Queue; it must never wait on its own pump. */
        status = drain(context, &reschedule);
        ++burst;

        KeAcquireSpinLock(&pump->Lock, &oldIrql);
        pump->CallbackActive = FALSE;
        pump->LastDrainStatus = status;
        if (reschedule) {
            if (pump->StopRequested)
                Increment(&pump->DroppedReschedules);
            else
                pump->LocalReschedule = TRUE;
        }
        KeReleaseSpinLock(&pump->Lock, oldIrql);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

NTSTATUS
BkyTeePumpInitialize(PBKY_TEE_PUMP pump)
{
    if (pump == NULL || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    /* Caller provides fresh zeroed storage and excludes all other callers here.
     * No public reset can erase a live handle or reinitialize a live spinlock. */
    if (pump->Signature == BKY_TEE_PUMP_SIGNATURE)
        return STATUS_DEVICE_BUSY;
    if (pump->Signature != 0)
        return STATUS_INVALID_DEVICE_STATE;

    RtlZeroMemory(pump, sizeof(*pump));
    KeInitializeSpinLock(&pump->Lock);
    KeInitializeEvent(&pump->KickEvent, SynchronizationEvent, FALSE);
    pump->State = BkyTeePumpInitialized;
    pump->Signature = BKY_TEE_PUMP_SIGNATURE;
    return STATUS_SUCCESS;
}

NTSTATUS
BkyTeePumpStart(PBKY_TEE_PUMP pump, PVOID context, BKY_TEE_PUMP_DRAIN drain)
{
    OBJECT_ATTRIBUTES attributes;
    CLIENT_ID clientId;
    HANDLE threadHandle = NULL;
    KIRQL oldIrql;
    NTSTATUS status;

    if (pump == NULL || drain == NULL || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    if (pump->Signature != BKY_TEE_PUMP_SIGNATURE)
        return STATUS_INVALID_DEVICE_STATE;

    KeAcquireSpinLock(&pump->Lock, &oldIrql);
    if (pump->State != BkyTeePumpInitialized) {
        KeReleaseSpinLock(&pump->Lock, oldIrql);
        return STATUS_DEVICE_BUSY;
    }
    pump->Context = context;
    pump->Drain = drain;
    pump->StopRequested = FALSE;
    pump->WorkerThread = NULL;
    pump->State = BkyTeePumpStarting;
    KeReleaseSpinLock(&pump->Lock, oldIrql);

    InitializeObjectAttributes(&attributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    RtlZeroMemory(&clientId, sizeof(clientId));
    status = PsCreateSystemThread(&threadHandle, SYNCHRONIZE, &attributes,
        NULL, &clientId, BkyTeePumpThread, pump);

    KeAcquireSpinLock(&pump->Lock, &oldIrql);
    if (!NT_SUCCESS(status)) {
        pump->Drain = NULL;
        pump->Context = NULL;
        pump->State = BkyTeePumpInitialized;
    } else {
        pump->ThreadHandle = threadHandle;
        pump->ThreadId = clientId.UniqueThread;
        /* Thread may already have observed an unexpected dispatcher failure.
         * Do not overwrite its quarantine or reopen admission in that case. */
        if (pump->State == BkyTeePumpStarting)
            pump->State = BkyTeePumpRunning;
    }
    KeReleaseSpinLock(&pump->Lock, oldIrql);
    return status;
}

NTSTATUS
BkyTeePumpQueue(PBKY_TEE_PUMP pump)
{
    KIRQL oldIrql;
    NTSTATUS status;

    if (pump == NULL || KeGetCurrentIrql() > DISPATCH_LEVEL)
        return STATUS_INVALID_PARAMETER;
    if (pump->Signature != BKY_TEE_PUMP_SIGNATURE)
        return STATUS_INVALID_DEVICE_STATE;

    KeAcquireSpinLock(&pump->Lock, &oldIrql);
    if (pump->State != BkyTeePumpRunning || pump->StopRequested)
        status = STATUS_DEVICE_NOT_READY;
    else if (pump->AcceptedKicks == MAXULONGLONG)
        status = STATUS_INTEGER_OVERFLOW;
    else {
        ++pump->AcceptedKicks;
        ++pump->PendingKicks;
        pump->Pending = TRUE;
        KeSetEvent(&pump->KickEvent, IO_NO_INCREMENT, FALSE);
        status = STATUS_SUCCESS;
    }
    KeReleaseSpinLock(&pump->Lock, oldIrql);
    return status;
}

NTSTATUS
BkyTeePumpStop(PBKY_TEE_PUMP pump)
{
    HANDLE threadHandle;
    KIRQL oldIrql;
    NTSTATUS status;

    if (pump == NULL || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    if (pump->Signature != BKY_TEE_PUMP_SIGNATURE)
        return STATUS_INVALID_DEVICE_STATE;

    KeAcquireSpinLock(&pump->Lock, &oldIrql);
    /* Reject self-join even when an external stopper already owns the join. */
    if (pump->WorkerThread != NULL &&
        pump->WorkerThread == KeGetCurrentThread()) {
        KeReleaseSpinLock(&pump->Lock, oldIrql);
        return STATUS_INVALID_DEVICE_STATE;
    }
    if (pump->State == BkyTeePumpStarting || pump->JoinActive) {
        KeReleaseSpinLock(&pump->Lock, oldIrql);
        return STATUS_DEVICE_BUSY;
    }
    if (pump->State == BkyTeePumpInitialized) {
        KeReleaseSpinLock(&pump->Lock, oldIrql);
        return STATUS_SUCCESS;
    }
    if (pump->ThreadHandle == NULL) {
        KeReleaseSpinLock(&pump->Lock, oldIrql);
        return STATUS_INVALID_DEVICE_STATE;
    }
    pump->JoinActive = TRUE;
    pump->StopRequested = TRUE;
    pump->State = BkyTeePumpStopping;
    DropPending(pump);
    threadHandle = pump->ThreadHandle;
    KeSetEvent(&pump->KickEvent, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&pump->Lock, oldIrql);

    /* A positive STATUS_TIMEOUT is not successful join. Do not close/free on
     * any unexpected return, even though this nonalertable wait has no timeout. */
    status = ZwWaitForSingleObject(threadHandle, FALSE, NULL);
    if (status == STATUS_SUCCESS)
        status = ZwClose(threadHandle);

    KeAcquireSpinLock(&pump->Lock, &oldIrql);
    pump->JoinActive = FALSE;
    pump->LastStopStatus = status;
    if (status != STATUS_SUCCESS) {
        pump->State = BkyTeePumpQuarantined;
        KeReleaseSpinLock(&pump->Lock, oldIrql);
        return status;
    }
    pump->ThreadHandle = NULL;
    pump->ThreadId = NULL;
    pump->WorkerThread = NULL;
    pump->Drain = NULL;
    pump->Context = NULL;
    pump->State = BkyTeePumpInitialized;
    KeReleaseSpinLock(&pump->Lock, oldIrql);
    return STATUS_SUCCESS;
}
