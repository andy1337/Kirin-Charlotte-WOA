/* SPDX-License-Identifier: GPL-2.0-only */
#include "bky-tee-scheduler.h"

static int
Enter(PBKY_TEE_SCHEDULER s)
{
    if(!s || !s->Configured || s->CallbackActive ||
       KeGetCurrentIrql()!=PASSIVE_LEVEL)return 0;
    s->CallbackActive=TRUE;return 1;
}
static int
Current(PBKY_TEE_SCHEDULER s,uint64_t generation)
{
    return generation==s->Generation &&
        s->OwnerCurrent(s->OriginalContext,generation);
}
static int
Matches(PBKY_TEE_SCHEDULER s,struct bky_sec_auth_provider_event key)
{
    return s->Active && key.generation==s->Key.Generation &&
        key.sequence==s->Key.Sequence && key.thread==s->Key.Thread;
}
static int
OwnerCurrent(void *context,uint64_t generation)
{
    PBKY_TEE_SCHEDULER s=context;
    if(!Enter(s))return 0;
    int result=Current(s,generation);
    s->CallbackActive=FALSE;return result;
}
static int
Read(void *context,uint64_t offset,void *out,size_t bytes,size_t *actual)
{
    PBKY_TEE_SCHEDULER s=context;
    if(!Enter(s))return -1;
    int result=-1;
    if(Current(s,s->Generation))
        result=s->Read(s->OriginalContext,offset,out,bytes,actual);
    s->CallbackActive=FALSE;return result;
}
static int
Register(void *context,struct bky_sec_auth_provider_event key)
{
    PBKY_TEE_SCHEDULER s=context;
    if(!Enter(s))return 0;
    int result=0;
    s->LastStatus=STATUS_INVALID_PARAMETER;
    if(s->Active) {s->LastStatus=STATUS_DEVICE_BUSY;goto done;}
    if(key.generation!=s->Generation || key.thread!=s->Thread ||
       !key.sequence || key.sequence<=s->LastSequence)goto done;
    if(!Current(s,key.generation)) {
        s->LastStatus=STATUS_DEVICE_NOT_READY;goto done;
    }
    BKY_TEE_EVENT_KEY local={key.generation,key.sequence,key.thread};
    s->LastStatus=BkyTeeEventRegisterKeyed(s->Events,local,&s->Token);
    if(s->LastStatus==STATUS_SUCCESS) {
        s->Key=local;s->LastSequence=key.sequence;s->Active=TRUE;result=1;
    }
done:
    s->CallbackActive=FALSE;return result;
}
static enum bky_sec_auth_provider_wait
Wait(void *context,struct bky_sec_auth_provider_event key,
    struct bky_sec_auth_provider_event *observed)
{
    PBKY_TEE_SCHEDULER s=context;
    if(!Enter(s))return BKY_SEC_WAIT_ERROR;
    enum bky_sec_auth_provider_wait result=BKY_SEC_WAIT_ERROR;
    BKY_TEE_EVENT_KEY local;
    s->LastStatus=STATUS_INVALID_PARAMETER;
    if(!observed || !Matches(s,key))goto done;
    if(!Current(s,key.generation)) {
        s->LastStatus=STATUS_DEVICE_NOT_READY;goto done;
    }
    s->LastStatus=BkyTeeEventWaitKeyed(s->Events,s->Token,
        s->TimeoutMilliseconds,&local);
    /* NT_SUCCESS(STATUS_TIMEOUT) is true: never use sign-based success here. */
    if(s->LastStatus==STATUS_TIMEOUT) {result=BKY_SEC_WAIT_TIMEOUT;goto done;}
    if(s->LastStatus!=STATUS_SUCCESS)goto done;
    if(local.Generation!=s->Key.Generation || local.Sequence!=s->Key.Sequence ||
       local.Thread!=s->Key.Thread) {
        s->LastStatus=STATUS_INVALID_DEVICE_STATE;goto done;
    }
    if(!Current(s,key.generation)) {
        s->LastStatus=STATUS_DEVICE_NOT_READY;goto done;
    }
    *observed=(struct bky_sec_auth_provider_event){local.Generation,
        local.Sequence,local.Thread};
    result=BKY_SEC_WAIT_EVENT;
done:
    s->CallbackActive=FALSE;return result;
}
static int
Unregister(void *context,struct bky_sec_auth_provider_event key)
{
    PBKY_TEE_SCHEDULER s=context;
    if(!Enter(s))return 0;
    int result=0;
    s->LastStatus=STATUS_INVALID_PARAMETER;
    if(!Matches(s,key))goto done;
    /* Local detach must work after external owner validation goes false. */
    s->LastStatus=BkyTeeEventUnregister(s->Events,s->Token);
    if(s->LastStatus==STATUS_SUCCESS) {
        s->Active=FALSE;
        s->Token=(BKY_TEE_EVENT_TOKEN){0};s->Key=(BKY_TEE_EVENT_KEY){0};
        result=1;
    }
done:
    s->CallbackActive=FALSE;return result;
}
NTSTATUS
BkyTeeSchedulerConfigure(PBKY_TEE_SCHEDULER s,PBKY_TEE_EVENTS events,
    struct bky_sec_auth_provider_config *config,ULONG timeout)
{
    if(!s || !events || !config || KeGetCurrentIrql()!=PASSIVE_LEVEL ||
       !timeout || timeout>15000 || !config->owner_current || !config->read ||
       !config->generation || !config->identity.thread ||
       !events->OwnerLifetimeTickets)return STATUS_INVALID_PARAMETER;
    if(s->Configured || s->Active || s->CallbackActive)return STATUS_DEVICE_BUSY;
    if(!events->Online || events->Generation!=config->generation)
        return STATUS_DEVICE_NOT_READY;
    /* Refuse accidentally wrapping another instance of this adapter. */
    if(config->owner_current==OwnerCurrent || config->read==Read)
        return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(s,sizeof(*s));
    s->Events=events;s->OriginalContext=config->context;
    s->OwnerCurrent=config->owner_current;s->Read=config->read;
    s->Generation=config->generation;s->Thread=config->identity.thread;
    s->TimeoutMilliseconds=timeout;s->LastStatus=STATUS_SUCCESS;
    s->Configured=TRUE;
    config->context=s;config->owner_current=OwnerCurrent;config->read=Read;
    config->register_event=Register;config->wait_event=Wait;
    config->unregister_event=Unregister;
    return STATUS_SUCCESS;
}
