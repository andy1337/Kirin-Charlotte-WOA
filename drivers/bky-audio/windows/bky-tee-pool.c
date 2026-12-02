/* SPDX-License-Identifier: GPL-2.0-only */
#include "bky-tee-pool.h"
static int
PoolCurrent(void *Context,uint64_t Generation)
{
    PBKY_TEE_POOL_OWNER owner=Context;
    return owner->Bound && owner->Pages!=NULL && owner->Pages->Pool!=NULL &&
        owner->Generation==Generation && owner->Validate!=NULL &&
        KeGetCurrentIrql()==PASSIVE_LEVEL &&
        owner->Validate(owner->PlatformOwner,Generation,owner->Pages->PoolPhysical,
            BKY_TEE_MEMORY_POOL_BYTES);
}
static int
PoolIdle(void *Context)
{
    PBKY_TEE_POOL_OWNER owner=Context;
    return PoolCurrent(owner,owner->Generation) && owner->ConduitIdle(owner->PlatformOwner);
}
static int
RangeValid(ULONG Offset,SIZE_T Bytes)
{
    return Bytes<=BKY_TEE_MEMORY_POOL_BYTES && Offset<=BKY_TEE_MEMORY_POOL_BYTES-Bytes;
}
static int
PoolErase(void *Context,uint32_t Offset,uint32_t Bytes)
{
    PBKY_TEE_POOL_OWNER owner=Context;
    /* Lease core already called Current. Owner pins generation and allocation
     * until the lease operation returns; erase is only local/unpinned memory. */
    NT_ASSERT(RangeValid(Offset,Bytes));
    NT_ASSERT(PoolCurrent(owner,owner->Generation));
    if(!RangeValid(Offset,Bytes) || !PoolCurrent(owner,owner->Generation))return 0;
    PUCHAR memory=(PUCHAR)owner->Pages->Pool+Offset;
    RtlSecureZeroMemory(memory,Bytes);
    owner->Sync(owner->PlatformOwner,memory,Bytes,TRUE);
    return 1;
}
static int
PoolCopyTo(void *Context,uint32_t Offset,const uint8_t *Source,size_t Bytes)
{
    PBKY_TEE_POOL_OWNER owner=Context;
    if(Source==NULL || !RangeValid(Offset,Bytes) ||
       !PoolCurrent(owner,owner->Generation))return 0;
    PUCHAR memory=(PUCHAR)owner->Pages->Pool+Offset;
    RtlCopyMemory(memory,Source,Bytes);
    owner->Sync(owner->PlatformOwner,memory,Bytes,TRUE);
    return 1;
}
static int
PoolCopyFrom(void *Context,uint32_t Offset,uint8_t *Target,size_t Bytes)
{
    PBKY_TEE_POOL_OWNER owner=Context;
    if(Target==NULL || !RangeValid(Offset,Bytes) ||
       !PoolCurrent(owner,owner->Generation))return 0;
    PUCHAR memory=(PUCHAR)owner->Pages->Pool+Offset;
    owner->Sync(owner->PlatformOwner,memory,Bytes,FALSE);
    RtlCopyMemory(Target,memory,Bytes);
    return 1;
}
static void
PoolBarrier(void *Context)
{
    PBKY_TEE_POOL_OWNER owner=Context;
    NT_ASSERT(PoolCurrent(owner,owner->Generation));
    UNREFERENCED_PARAMETER(owner);
    KeMemoryBarrier();
}
NTSTATUS
BkyTeePoolBindOwned(PBKY_TEE_POOL_OWNER Owner,PBKY_TEE_PAGES Pages,
    ULONGLONG Generation,PVOID PlatformOwner,BKY_TEE_VALIDATE_POOL Validate,
    BKY_TEE_CONDUIT_IDLE ConduitIdle,BKY_TEE_SYNC_POOL Sync,
    struct bky_tee_memory_ops *MemoryOps,struct bky_tee_call_io *CallIo)
{
    if(Owner==NULL || Pages==NULL || !Pages->Initialized ||
       !Pages->RegistrationAttempted || Pages->Pool==NULL || !Generation ||
       PlatformOwner==NULL || Validate==NULL || ConduitIdle==NULL || Sync==NULL ||
       MemoryOps==NULL || CallIo==NULL || KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    if(!Validate(PlatformOwner,Generation,Pages->PoolPhysical,BKY_TEE_MEMORY_POOL_BYTES))
        return STATUS_DEVICE_NOT_READY;
    RtlZeroMemory(Owner,sizeof(*Owner));Owner->Pages=Pages;Owner->PlatformOwner=PlatformOwner;
    Owner->Generation=Generation;Owner->Validate=Validate;Owner->ConduitIdle=ConduitIdle;
    Owner->Sync=Sync;Owner->Bound=TRUE;
    *MemoryOps=(struct bky_tee_memory_ops){Owner,PoolCurrent,PoolErase};
    *CallIo=(struct bky_tee_call_io){Owner,PoolCurrent,PoolIdle,PoolCopyTo,
        PoolCopyFrom,PoolBarrier,PoolBarrier};
    return STATUS_SUCCESS;
}
