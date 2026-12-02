/* SPDX-License-Identifier: GPL-2.0-only */
#include "bky-tee-memory.h"

static PVOID
AllocateContiguous(SIZE_T Bytes, PHYSICAL_ADDRESS *Physical)
{
    PHYSICAL_ADDRESS low,high,boundary;
    PVOID memory;
    SIZE_T offset;
    low.QuadPart=0;high.QuadPart=MAXLONGLONG;boundary.QuadPart=0;
    memory=MmAllocateContiguousMemorySpecifyCacheNode(Bytes,low,high,boundary,
        MmCached,MM_ANY_NODE_OK);
    if(memory==NULL)return NULL;
    *Physical=MmGetPhysicalAddress(memory);
    if(Physical->QuadPart<=0 || (Physical->QuadPart&4095)!=0 ||
       (ULONGLONG)Physical->QuadPart>MAXULONGLONG-Bytes)goto invalid;
    for(offset=0;offset<Bytes;offset+=4096) {
        PHYSICAL_ADDRESS page=MmGetPhysicalAddress((PUCHAR)memory+offset);
        if((ULONGLONG)page.QuadPart!=(ULONGLONG)Physical->QuadPart+offset)
            goto invalid;
    }
    RtlSecureZeroMemory(memory,Bytes);
    KeMemoryBarrier();
    return memory;
invalid:
    /* Never registered: all references are local and this function owns them. */
    MmFreeContiguousMemorySpecifyCache(memory,Bytes,MmCached);
    Physical->QuadPart=0;
    return NULL;
}

static VOID
FreeLocal(PVOID *Address,SIZE_T Bytes,PHYSICAL_ADDRESS *Physical)
{
    if(*Address!=NULL) {
        RtlSecureZeroMemory(*Address,Bytes);
        KeMemoryBarrier();
        MmFreeContiguousMemorySpecifyCache(*Address,Bytes,MmCached);
        *Address=NULL;
    }
    Physical->QuadPart=0;
}

NTSTATUS
BkyTeePagesInitialize(PBKY_TEE_PAGES Pages)
{
    if(Pages==NULL || KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    /* Fresh or independently quiesced descriptor only; caller must NOT use
     * initialization as a way to discard an outstanding secure registration. */
    RtlZeroMemory(Pages,sizeof(*Pages));
    ExInitializeFastMutex(&Pages->Mutex);
    Pages->Initialized=TRUE;
    return STATUS_SUCCESS;
}

NTSTATUS
BkyTeePagesAllocateLocal(PBKY_TEE_PAGES Pages)
{
    NTSTATUS status=STATUS_INSUFFICIENT_RESOURCES;
    if(Pages==NULL || !Pages->Initialized || KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    ExAcquireFastMutex(&Pages->Mutex);
    if(Pages->RegistrationAttempted || Pages->CommandPage!=NULL ||
       Pages->RegistrationOperation!=NULL || Pages->Pool!=NULL ||
       Pages->NotificationPage!=NULL) {
        status=STATUS_INVALID_DEVICE_STATE;goto done;
    }
    Pages->CommandPage=AllocateContiguous(4096,&Pages->CommandPhysical);
    if(Pages->CommandPage==NULL)goto failed;
    Pages->RegistrationOperation=AllocateContiguous(4096,&Pages->OperationPhysical);
    if(Pages->RegistrationOperation==NULL)goto failed;
    Pages->Pool=AllocateContiguous(BKY_TEE_MEMORY_POOL_BYTES,&Pages->PoolPhysical);
    if(Pages->Pool==NULL)goto failed;
    Pages->NotificationPage=AllocateContiguous(4096,&Pages->NotificationPhysical);
    if(Pages->NotificationPage==NULL)goto failed;
    status=STATUS_SUCCESS;goto done;
failed:
    FreeLocal(&Pages->NotificationPage,4096,&Pages->NotificationPhysical);
    FreeLocal(&Pages->Pool,BKY_TEE_MEMORY_POOL_BYTES,&Pages->PoolPhysical);
    FreeLocal(&Pages->RegistrationOperation,4096,&Pages->OperationPhysical);
    FreeLocal(&Pages->CommandPage,4096,&Pages->CommandPhysical);
done:
    ExReleaseFastMutex(&Pages->Mutex);
    return status;
}

NTSTATUS
BkyTeePagesMarkRegistrationAttempt(PBKY_TEE_PAGES Pages)
{
    NTSTATUS status=STATUS_INVALID_DEVICE_STATE;
    if(Pages==NULL || !Pages->Initialized || KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    ExAcquireFastMutex(&Pages->Mutex);
    if(!Pages->RegistrationAttempted && Pages->CommandPage!=NULL &&
       Pages->RegistrationOperation!=NULL && Pages->Pool!=NULL &&
       Pages->NotificationPage!=NULL) {
        Pages->RegistrationAttempted=TRUE;
        status=STATUS_SUCCESS;
    }
    ExReleaseFastMutex(&Pages->Mutex);
    return status;
}

NTSTATUS
BkyTeePagesDisposeLocal(PBKY_TEE_PAGES Pages)
{
    NTSTATUS status=STATUS_SUCCESS;
    if(Pages==NULL || !Pages->Initialized || KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    ExAcquireFastMutex(&Pages->Mutex);
    if(Pages->RegistrationAttempted) {
        /* Never assume a failed/timed-out call left the secure side without
         * references. There is intentionally no force-free/reset switch. */
        status=STATUS_DEVICE_BUSY;
    } else {
        FreeLocal(&Pages->NotificationPage,4096,&Pages->NotificationPhysical);
        FreeLocal(&Pages->Pool,BKY_TEE_MEMORY_POOL_BYTES,&Pages->PoolPhysical);
        FreeLocal(&Pages->RegistrationOperation,4096,&Pages->OperationPhysical);
        FreeLocal(&Pages->CommandPage,4096,&Pages->CommandPhysical);
    }
    ExReleaseFastMutex(&Pages->Mutex);
    return status;
}
