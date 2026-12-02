/* SPDX-License-Identifier: GPL-2.0-only */
#include "bky-tee-queue.h"

static int
QueueCurrent(void *Context,uint64_t Generation)
{
    PBKY_TEE_QUEUE_OWNER owner=Context;
    return owner->Pages!=NULL && owner->Pages->CommandPage!=NULL &&
        owner->Generation==Generation && owner->Validate!=NULL &&
        owner->Validate(owner->PlatformOwner,Generation,owner->Pages->CommandPhysical);
}
static int
QueueTryLock(void *Context)
{
    PBKY_TEE_QUEUE_OWNER owner=Context;
    volatile LONG *lock;
    if(owner->LockHeld || KeGetCurrentIrql()>DISPATCH_LEVEL)return 0;
    /* Mirror vendor preempt-disable: do not get descheduled while holding a
     * cross-world lock. Bounded CAS attempt; never spin waiting for secure side. */
    KeRaiseIrql(DISPATCH_LEVEL,&owner->LockIrql);
    lock=(volatile LONG *)((PUCHAR)owner->Pages->CommandPage+BKY_TEE_LOCK);
    if(InterlockedCompareExchange(lock,1,0)!=0) {
        KeLowerIrql(owner->LockIrql);return 0;
    }
    owner->LockHeld=TRUE;return 1;
}
static void
QueueUnlock(void *Context)
{
    PBKY_TEE_QUEUE_OWNER owner=Context;
    volatile LONG *lock=(volatile LONG *)((PUCHAR)owner->Pages->CommandPage+BKY_TEE_LOCK);
    NT_ASSERT(owner->LockHeld);
    KeMemoryBarrier();
    /* Do not clear a lock with an unconditional write if its state corrupted. */
    LONG previous=InterlockedCompareExchange(lock,0,1);
    NT_ASSERT(previous==1);
    UNREFERENCED_PARAMETER(previous);
    owner->LockHeld=FALSE;KeLowerIrql(owner->LockIrql);
}
static uint32_t
QueueRead32(void *Context,uint32_t Offset)
{
    PBKY_TEE_QUEUE_OWNER owner=Context;
    NT_ASSERT(owner->LockHeld && Offset%4==0 && Offset<=4092);
    return *(volatile ULONG *)((PUCHAR)owner->Pages->CommandPage+Offset);
}
static void
QueueWrite32(void *Context,uint32_t Offset,uint32_t Value)
{
    PBKY_TEE_QUEUE_OWNER owner=Context;
    NT_ASSERT(owner->LockHeld && Offset%4==0 && Offset<=4092);
    *(volatile ULONG *)((PUCHAR)owner->Pages->CommandPage+Offset)=Value;
}
static void
QueueCopyFrom(void *Context,uint32_t Offset,uint8_t *Out,size_t Bytes)
{
    PBKY_TEE_QUEUE_OWNER owner=Context;
    volatile UCHAR *source=(volatile UCHAR *)owner->Pages->CommandPage+Offset;
    NT_ASSERT(owner->LockHeld && Bytes<=4096 && Offset<=4096-Bytes);
    for(size_t i=0;i<Bytes;i++)Out[i]=source[i];
}
static void
QueueCopyTo(void *Context,uint32_t Offset,const uint8_t *In,size_t Bytes)
{
    PBKY_TEE_QUEUE_OWNER owner=Context;
    volatile UCHAR *target=(volatile UCHAR *)owner->Pages->CommandPage+Offset;
    NT_ASSERT(owner->LockHeld && Bytes<=4096 && Offset<=4096-Bytes);
    for(size_t i=0;i<Bytes;i++)target[i]=In[i];
}
static void
QueueBarrier(void *Context)
{
    PBKY_TEE_QUEUE_OWNER owner=Context;
    NT_ASSERT(owner->LockHeld);
    UNREFERENCED_PARAMETER(owner);
    KeMemoryBarrier();
}
NTSTATUS
BkyTeeQueueBindOwned(PBKY_TEE_QUEUE_OWNER Owner,PBKY_TEE_PAGES Pages,
    ULONGLONG Generation,PVOID PlatformOwner,BKY_TEE_VALIDATE_QUEUE Validate)
{
    struct bky_tee_queue_io io;
    if(Owner==NULL || Pages==NULL || !Pages->Initialized ||
       !Pages->RegistrationAttempted || Pages->CommandPage==NULL ||
       !Generation || Validate==NULL || KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    if(!Validate(PlatformOwner,Generation,Pages->CommandPhysical))
        return STATUS_DEVICE_NOT_READY;
    /* Owner MUST be fresh: do not call again while queue tokens/callbacks live.
     * Reattach the local core using its existing monotonic Tickets if needed. */
    RtlZeroMemory(Owner,sizeof(*Owner));Owner->Pages=Pages;
    Owner->PlatformOwner=PlatformOwner;Owner->Validate=Validate;Owner->Generation=Generation;
    io=(struct bky_tee_queue_io){Owner,QueueCurrent,QueueTryLock,QueueUnlock,
        QueueRead32,QueueWrite32,QueueCopyFrom,QueueCopyTo,QueueBarrier,QueueBarrier};
    enum bky_tee_queue_status result=bky_tee_queue_attach(&Owner->Queue,&io,
        Generation,&Owner->Tickets);
    return result==BKY_TEE_QUEUE_OK?STATUS_SUCCESS:STATUS_DEVICE_NOT_READY;
}
