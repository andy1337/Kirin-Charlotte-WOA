/* SPDX-License-Identifier: GPL-2.0-only */
#include "bky-tee-notify.h"
static int
NotifyCurrent(void *Context,uint64_t Generation)
{
    PBKY_TEE_NOTIFY_OWNER o=Context;
    return o->Initialized && !o->Faulted && o->Bound && o->Generation==Generation &&
        KeGetCurrentIrql()==PASSIVE_LEVEL && o->Pages!=NULL &&
        o->Pages->NotificationPage!=NULL && o->Events!=NULL &&
        o->Events->Generation==Generation && o->Events->Online &&
        o->Validate(o->PlatformOwner,Generation,o->Pages->NotificationPhysical,4096);
}
static uint32_t
NotifyRead32(void *Context,uint32_t Offset)
{
    PBKY_TEE_NOTIFY_OWNER o=Context;
    NT_ASSERT(Offset<=4092 && Offset%4==0);
    volatile ULONG *p=(volatile ULONG *)((PUCHAR)o->Pages->NotificationPage+Offset);
    o->Sync(o->PlatformOwner,(PVOID)p,4,FALSE);
    return *p;
}
static void
NotifyCopy(void *Context,uint32_t Offset,uint8_t *Out,size_t Bytes)
{
    PBKY_TEE_NOTIFY_OWNER o=Context;
    NT_ASSERT(Bytes<=4096 && Offset<=4096-Bytes);
    volatile UCHAR *p=(volatile UCHAR *)o->Pages->NotificationPage+Offset;
    o->Sync(o->PlatformOwner,(PVOID)p,Bytes,FALSE);
    for(size_t i=0;i<Bytes;i++)Out[i]=p[i];
}
static uint32_t
NotifyCas(void *Context,uint32_t Offset,uint32_t Expected,uint32_t Value)
{
    PBKY_TEE_NOTIFY_OWNER o=Context;
    NT_ASSERT(Offset<=4092 && Offset%4==0);
    volatile LONG *p=(volatile LONG *)((PUCHAR)o->Pages->NotificationPage+Offset);
    /* Platform must prove secure producer never rewrites filled records and
     * atomic CAS participates in the same coherency domain. Sync is not a
     * substitute for those conditions. */
    o->Sync(o->PlatformOwner,(PVOID)p,4,FALSE);
    LONG old=InterlockedCompareExchange(p,(LONG)Value,(LONG)Expected);
    o->Sync(o->PlatformOwner,(PVOID)p,4,TRUE);
    return (uint32_t)old;
}
static void
NotifyBarrier(void *Context)
{
    UNREFERENCED_PARAMETER(Context);KeMemoryBarrier();
}
static void
NotifyIncrement(void *Context,uint32_t Offset)
{
    PBKY_TEE_NOTIFY_OWNER o=Context;
    NT_ASSERT(Offset==4044 || Offset==4052 || Offset==4060);
    volatile LONG *p=(volatile LONG *)((PUCHAR)o->Pages->NotificationPage+Offset);
    InterlockedIncrement(p);o->Sync(o->PlatformOwner,(PVOID)p,4,TRUE);
}
static int
Deliver(void *Context,const struct bky_tee_notify_event *Event)
{
    PBKY_TEE_NOTIFY_OWNER o=Context;
    if(!NotifyCurrent(o,o->Generation))return -1;
    if(Event->type==BKY_TEE_NOTIFY_WAKEUP) {
        NTSTATUS status=BkyTeeEventSignalThread(o->Events,o->Generation,Event->thread);
        /* Late notifications for completed threads need no new request. */
        return status==STATUS_SUCCESS || status==STATUS_NOT_FOUND ? 0 : -1;
    }
    return o->Other(o->PlatformOwner,Event);
}
static int
Broadcast(void *Context)
{
    PBKY_TEE_NOTIFY_OWNER o=Context;
    return BkyTeeEventsBroadcast(o->Events,o->Generation)==STATUS_SUCCESS?0:-1;
}
static int
FiqLoss(void *Context,uint64_t Target)
{
    PBKY_TEE_NOTIFY_OWNER o=Context;
    if(!NotifyCurrent(o,o->Generation))return -1;
    return o->FiqLoss(o->PlatformOwner,Target);
}
static void
NotifyFault(PBKY_TEE_NOTIFY_OWNER Owner)
{
    /* Local fail-closed state only. No secure-page access or unregister. */
    Owner->Faulted=TRUE;Owner->Bound=FALSE;
    BkyTeeEventsInvalidate(Owner->Events);
}
NTSTATUS
BkyTeeNotifyBindOwned(PBKY_TEE_NOTIFY_OWNER Owner,PBKY_TEE_PAGES Pages,
    PBKY_TEE_EVENTS Events,ULONGLONG Generation,PVOID PlatformOwner,
    BKY_TEE_VALIDATE_NOTIFY Validate,BKY_TEE_SYNC_POOL Sync,
    BKY_TEE_OTHER_NOTIFY Other,BKY_TEE_FIQ_LOSS Loss)
{
    if(Owner==NULL || KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    /* Never erase an existing binding, even after it faults. Caller supplied
     * zero-init storage; this marker is lifecycle state, not resource proof. */
    if(Owner->Initialized || Owner->Bound || Owner->Faulted)
        return STATUS_INVALID_DEVICE_STATE;
    if(Pages==NULL || !Pages->Initialized ||
       !Pages->RegistrationAttempted || Pages->NotificationPage==NULL ||
       Events==NULL || !Events->Online || Events->Generation!=Generation ||
       !Generation || PlatformOwner==NULL || Validate==NULL || Sync==NULL ||
       Other==NULL || Loss==NULL)
        return STATUS_INVALID_PARAMETER;
    if(!Validate(PlatformOwner,Generation,Pages->NotificationPhysical,4096))
        return STATUS_DEVICE_NOT_READY;
    Owner->Initialized=TRUE;Owner->Pages=Pages;Owner->Events=Events;
    Owner->PlatformOwner=PlatformOwner;Owner->Validate=Validate;Owner->Sync=Sync;
    Owner->Other=Other;Owner->FiqLoss=Loss;Owner->Generation=Generation;Owner->Bound=TRUE;
    struct bky_tee_notify_io io={Owner,NotifyCurrent,NotifyRead32,NotifyCopy,
        NotifyCas,NotifyBarrier,NotifyBarrier,NotifyIncrement};
    if(bky_tee_notify_attach(&Owner->Notify,&io,Generation)!=BKY_TEE_NOTIFY_OK) {
        NotifyFault(Owner);return STATUS_DEVICE_NOT_READY;
    }
    return STATUS_SUCCESS;
}
NTSTATUS
BkyTeeNotifyWorkerDrain(PBKY_TEE_NOTIFY_OWNER Owner,SIZE_T Budget,
    struct bky_tee_notify_result *Result)
{
    if(Owner==NULL || Result==NULL || !Budget || KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    if(!Owner->Initialized || Owner->Faulted)return STATUS_DEVICE_NOT_READY;
    if(!NotifyCurrent(Owner,Owner->Generation)) {
        NotifyFault(Owner);return STATUS_DEVICE_NOT_READY;
    }
    enum bky_tee_notify_status status=bky_tee_notify_drain(&Owner->Notify,
        Budget,Deliver,Owner,Result);
    if(status!=BKY_TEE_NOTIFY_OK) {
        NotifyFault(Owner);
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    if(!Result->reschedule) {
        struct bky_tee_notify_missed_result missed;
        status=bky_tee_notify_missed(&Owner->Notify,Broadcast,FiqLoss,Owner,&missed);
        if(status==BKY_TEE_NOTIFY_RACE)Result->reschedule=1;
        else if(status!=BKY_TEE_NOTIFY_OK) {
            NotifyFault(Owner);
            return STATUS_DEVICE_PROTOCOL_ERROR;
        }
    }
    return STATUS_SUCCESS;
}
