/* SPDX-License-Identifier: GPL-2.0-only */
#include "bky-tee-conduit.h"
/* Private mechanism only. No caller in DriverEntry/PnP/D0 reaches this thunk. */
extern VOID BkyTeeSmccc32Thunk(const uint32_t Request[8],uint32_t Response[8]);
static const uint8_t PartitionUuid[16]={0x48,0x61,0x78,0xe0,0xe7,0xf8,0x11,0xe3,
    0xbc,0x5e,0,2,0xa5,0xd5,0xc5,0x1b};

NTSTATUS
BkyTeeConduitInitialize(PBKY_TEE_CONDUIT Conduit)
{
    if(Conduit==NULL || KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_INVALID_PARAMETER;
    /* Fresh/quiesced nonpaged owner descriptor only, not an abort path. */
    RtlZeroMemory(Conduit,sizeof(*Conduit));
    ExInitializeFastMutex(&Conduit->Mutex);Conduit->Initialized=TRUE;
    return STATUS_SUCCESS;
}
NTSTATUS
BkyTeeConduitBind(PBKY_TEE_CONDUIT Conduit,PVOID Owner,
    BKY_TEE_VALIDATE_CONDUIT Validate,const struct bky_tee_ffa_identity *Identity)
{
    NTSTATUS status=STATUS_DEVICE_NOT_READY;
    if(Conduit==NULL || !Conduit->Initialized || Owner==NULL || Validate==NULL ||
       Identity==NULL || !Identity->generation || Identity->source>=0x8000 ||
       Identity->destination<0x8000 || Identity->destination==0xffff ||
       KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    for(unsigned i=0;i<16;i++)if(Identity->partition_uuid[i]!=PartitionUuid[i])
        return STATUS_INVALID_PARAMETER;
    if(!ExTryToAcquireFastMutex(&Conduit->Mutex))return STATUS_DEVICE_BUSY;
    if(Conduit->Bound || Conduit->Faulted)status=STATUS_INVALID_DEVICE_STATE;
    else if(Validate(Owner,Identity)) {
        Conduit->Owner=Owner;Conduit->Validate=Validate;
        Conduit->Identity=*Identity;Conduit->Bound=TRUE;status=STATUS_SUCCESS;
    }
    ExReleaseFastMutex(&Conduit->Mutex);return status;
}
int
BkyTeeConduitCall(void *Context,const uint32_t Request[8],uint32_t Response[8])
{
    PBKY_TEE_CONDUIT conduit=Context;
    uint32_t request[8],response[8]={0};
    int status=-1;
    if(conduit==NULL || !conduit->Initialized || Request==NULL || Response==NULL ||
       KeGetCurrentIrql()!=PASSIVE_LEVEL)return -1;
    /* Snapshot so input/output aliasing cannot overwrite the request midcall. */
    for(unsigned i=0;i<8;i++)request[i]=Request[i];
    if(!ExTryToAcquireFastMutex(&conduit->Mutex))return -1;
    if(!conduit->Bound || conduit->Faulted || conduit->Validate==NULL ||
       !conduit->Validate(conduit->Owner,&conduit->Identity))goto done;
    if(request[0]==BKY_TEE_FFA_DIRECT_REQ) {
        uint32_t pair=((uint32_t)conduit->Identity.source<<16)|conduit->Identity.destination;
        if(request[1]!=pair || request[2] || request[7]!=BKY_TEE_TSP_REQUEST)
            goto done;
    } else if(request[0]==BKY_TEE_FFA_RUN) {
        if((request[1]>>16)!=conduit->Identity.destination)goto done;
        for(unsigned i=2;i<8;i++)if(request[i])goto done;
    } else goto done;
    /* No exception-catching fiction: on a platform without the approved
     * conduit this can fault or hang. Validation must prove it BEFORE binding.
     * FAST_MUTEX raises IRQL to APC_LEVEL during call, so no pageable/provider
     * wait/IRQ-dependent action is permitted in validation or this thunk. */
    KeMemoryBarrier();
    BkyTeeSmccc32Thunk(request,response);
    KeMemoryBarrier();
    if(!conduit->Validate(conduit->Owner,&conduit->Identity)) {
        conduit->Faulted=TRUE;goto done;
    }
    for(unsigned i=0;i<8;i++)Response[i]=response[i];
    status=0;
done:
    ExReleaseFastMutex(&conduit->Mutex);return status;
}
void
BkyTeeConduitInvalidate(PBKY_TEE_CONDUIT Conduit)
{
    /* Called only by the externally serialized platform owner after its
     * worker is quiesced; never concurrently with Call or as an SMC cancel. */
    if(Conduit!=NULL && Conduit->Initialized)Conduit->Faulted=TRUE;
}
