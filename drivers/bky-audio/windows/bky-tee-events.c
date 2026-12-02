/* SPDX-License-Identifier: GPL-2.0-only */
#include "bky-tee-events.h"
static BOOLEAN
ValidToken(PBKY_TEE_EVENTS Events,BKY_TEE_EVENT_TOKEN Token)
{
    return Token.Slot<BKY_TEE_EVENT_SLOTS && Token.Ticket!=0 &&
        Token.Generation==Events->Generation &&
        Events->Entries[Token.Slot].Active &&
        Events->Entries[Token.Slot].Ticket==Token.Ticket &&
        Events->Entries[Token.Slot].Thread==Token.Thread;
}
NTSTATUS
BkyTeeEventsInitialize(PBKY_TEE_EVENTS Events,ULONGLONG Generation,
    ULONGLONG *Tickets)
{
    if(Events==NULL || Tickets==NULL || !Generation ||
       KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(Events,sizeof(*Events));KeInitializeSpinLock(&Events->Lock);
    for(ULONG i=0;i<BKY_TEE_EVENT_SLOTS;i++)
        KeInitializeEvent(&Events->Entries[i].Event,SynchronizationEvent,FALSE);
    Events->Generation=Generation;Events->OwnerLifetimeTickets=Tickets;
    Events->Online=TRUE;return STATUS_SUCCESS;
}
static NTSTATUS
RegisterEvent(PBKY_TEE_EVENTS Events,ULONG Thread,
    const BKY_TEE_EVENT_KEY *Key,PBKY_TEE_EVENT_TOKEN Token)
{
    KIRQL old;NTSTATUS status=STATUS_INSUFFICIENT_RESOURCES;
    if(Events==NULL || !Events->OwnerLifetimeTickets || !Thread || Token==NULL ||
       KeGetCurrentIrql()>DISPATCH_LEVEL)return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&Events->Lock,&old);
    if(!Events->Online || (Key && Key->Generation!=Events->Generation)) {
        status=STATUS_DEVICE_NOT_READY;goto done;
    }
    if(*Events->OwnerLifetimeTickets==MAXULONGLONG) {
        status=STATUS_INTEGER_OVERFLOW;goto done;
    }
    for(ULONG i=0;i<BKY_TEE_EVENT_SLOTS;i++)
        if(Events->Entries[i].Active && Events->Entries[i].Thread==Thread) {
            status=STATUS_DEVICE_BUSY;goto done;
        }
    for(ULONG i=0;i<BKY_TEE_EVENT_SLOTS;i++) {
        BKY_TEE_PENDING_EVENT *entry=&Events->Entries[i];
        if(entry->Active)continue;
        KeClearEvent(&entry->Event);entry->Waiting=FALSE;
        entry->Thread=Thread;entry->Ticket=++*Events->OwnerLifetimeTickets;
        entry->Key=Key?*Key:(BKY_TEE_EVENT_KEY){0};
        entry->Active=TRUE;
        *Token=(BKY_TEE_EVENT_TOKEN){Events->Generation,entry->Ticket,Thread,i};
        status=STATUS_SUCCESS;break;
    }
done:
    KeReleaseSpinLock(&Events->Lock,old);return status;
}
NTSTATUS
BkyTeeEventRegister(PBKY_TEE_EVENTS Events,ULONG Thread,
    PBKY_TEE_EVENT_TOKEN Token)
{
    return RegisterEvent(Events,Thread,NULL,Token);
}
NTSTATUS
BkyTeeEventRegisterKeyed(PBKY_TEE_EVENTS Events,BKY_TEE_EVENT_KEY Key,
    PBKY_TEE_EVENT_TOKEN Token)
{
    if(!Key.Generation || !Key.Sequence)return STATUS_INVALID_PARAMETER;
    return RegisterEvent(Events,Key.Thread,&Key,Token);
}
NTSTATUS
BkyTeeEventSignalThread(PBKY_TEE_EVENTS Events,ULONGLONG Generation,ULONG Thread)
{
    KIRQL old;NTSTATUS status=STATUS_NOT_FOUND;
    if(Events==NULL || !Events->OwnerLifetimeTickets || !Thread ||
       KeGetCurrentIrql()>DISPATCH_LEVEL)return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&Events->Lock,&old);
    if(!Events->Online || Generation!=Events->Generation) {
        status=STATUS_DEVICE_NOT_READY;goto done;
    }
    for(ULONG i=0;i<BKY_TEE_EVENT_SLOTS;i++)
        if(Events->Entries[i].Active && Events->Entries[i].Thread==Thread) {
            KeSetEvent(&Events->Entries[i].Event,IO_NO_INCREMENT,FALSE);
            status=STATUS_SUCCESS;break;
        }
done:
    KeReleaseSpinLock(&Events->Lock,old);return status;
}
NTSTATUS
BkyTeeEventsBroadcast(PBKY_TEE_EVENTS Events,ULONGLONG Generation)
{
    KIRQL old;NTSTATUS status=STATUS_SUCCESS;
    if(Events==NULL || !Events->OwnerLifetimeTickets ||
       KeGetCurrentIrql()>DISPATCH_LEVEL)return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&Events->Lock,&old);
    if(!Events->Online || Generation!=Events->Generation)status=STATUS_DEVICE_NOT_READY;
    else for(ULONG i=0;i<BKY_TEE_EVENT_SLOTS;i++)if(Events->Entries[i].Active)
        KeSetEvent(&Events->Entries[i].Event,IO_NO_INCREMENT,FALSE);
    KeReleaseSpinLock(&Events->Lock,old);return status;
}
static NTSTATUS
WaitEvent(PBKY_TEE_EVENTS Events,BKY_TEE_EVENT_TOKEN Token,ULONG Timeout,
    PBKY_TEE_EVENT_KEY ObservedKey)
{
    KIRQL old;NTSTATUS status;LARGE_INTEGER interval;
    if(Events==NULL || !Events->OwnerLifetimeTickets || !Timeout || Timeout>15000 ||
       KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&Events->Lock,&old);
    if(!ValidToken(Events,Token)) {status=STATUS_NOT_FOUND;goto unlock;}
    if(!Events->Online) {status=STATUS_DEVICE_NOT_READY;goto unlock;}
    if(ObservedKey && !Events->Entries[Token.Slot].Key.Sequence) {
        status=STATUS_INVALID_DEVICE_STATE;goto unlock;
    }
    if(Events->Entries[Token.Slot].Waiting) {status=STATUS_DEVICE_BUSY;goto unlock;}
    Events->Entries[Token.Slot].Waiting=TRUE;
    KeReleaseSpinLock(&Events->Lock,old);
    interval.QuadPart=-((LONGLONG)Timeout*10000);
    /* SynchronizationEvent consumes a signal atomically; don't KeClearEvent
     * after this wait, which would lose a second wake racing the return. */
    status=KeWaitForSingleObject(&Events->Entries[Token.Slot].Event,
        Executive,KernelMode,FALSE,&interval);
    KeAcquireSpinLock(&Events->Lock,&old);
    if(!ValidToken(Events,Token)) {
        status=STATUS_INVALID_DEVICE_STATE;goto unlock;
    }
    Events->Entries[Token.Slot].Waiting=FALSE;
    if(!Events->Online)status=STATUS_DEVICE_NOT_READY;
    /* STATUS_TIMEOUT is positive. Only exact STATUS_SUCCESS observes a key. */
    if(status==STATUS_SUCCESS && ObservedKey)
        *ObservedKey=Events->Entries[Token.Slot].Key;
unlock:
    KeReleaseSpinLock(&Events->Lock,old);return status;
}
NTSTATUS
BkyTeeEventWait(PBKY_TEE_EVENTS Events,BKY_TEE_EVENT_TOKEN Token,ULONG Timeout)
{
    return WaitEvent(Events,Token,Timeout,NULL);
}
NTSTATUS
BkyTeeEventWaitKeyed(PBKY_TEE_EVENTS Events,BKY_TEE_EVENT_TOKEN Token,
    ULONG Timeout,PBKY_TEE_EVENT_KEY ObservedKey)
{
    if(ObservedKey==NULL)return STATUS_INVALID_PARAMETER;
    return WaitEvent(Events,Token,Timeout,ObservedKey);
}
NTSTATUS
BkyTeeEventUnregister(PBKY_TEE_EVENTS Events,BKY_TEE_EVENT_TOKEN Token)
{
    KIRQL old;NTSTATUS status=STATUS_SUCCESS;
    if(Events==NULL || !Events->OwnerLifetimeTickets ||
       KeGetCurrentIrql()>DISPATCH_LEVEL)return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&Events->Lock,&old);
    if(!ValidToken(Events,Token))status=STATUS_NOT_FOUND;
    else if(Events->Entries[Token.Slot].Waiting)status=STATUS_DEVICE_BUSY;
    else {
        Events->Entries[Token.Slot].Active=FALSE;
        KeClearEvent(&Events->Entries[Token.Slot].Event);
    }
    KeReleaseSpinLock(&Events->Lock,old);return status;
}
VOID
BkyTeeEventsInvalidate(PBKY_TEE_EVENTS Events)
{
    KIRQL old;
    if(Events==NULL || !Events->OwnerLifetimeTickets ||
       KeGetCurrentIrql()>DISPATCH_LEVEL)return;
    KeAcquireSpinLock(&Events->Lock,&old);Events->Online=FALSE;
    for(ULONG i=0;i<BKY_TEE_EVENT_SLOTS;i++)if(Events->Entries[i].Active)
        KeSetEvent(&Events->Entries[i].Event,IO_NO_INCREMENT,FALSE);
    KeReleaseSpinLock(&Events->Lock,old);
}
