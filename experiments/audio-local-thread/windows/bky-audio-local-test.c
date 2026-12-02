/* SPDX-License-Identifier: GPL-2.0-only */
#include "bky-audio-local-test.h"
#include "bky-tee-memory.h"
#include "bky-tee-events.h"
#include "bky-tee-pump.h"

#define BKY_LOCAL_WAIT_MS 2000u
#define BKY_LOCAL_GENERATION 1ull
#define BKY_LOCAL_THREAD 1u

/* Entire worker-visible lifetime is nonpaged heap storage, including tickets.
 * This is synthetic LOCAL state. No firmware/notification page is read. */
typedef struct _BKY_LOCAL_THREAD_TEST {
    BKY_TEE_PUMP Pump;
    BKY_TEE_EVENTS Events;
    ULONGLONG Tickets;
    HANDLE CallerThread;
    KEVENT DrainDone;
    volatile LONG DrainCount;
    volatile LONG WrongThread;
    volatile LONG DrainStatus;
} BKY_LOCAL_THREAD_TEST, *PBKY_LOCAL_THREAD_TEST;

static NTSTATUS
BkyLocalDrain(PVOID Context,BOOLEAN *Reschedule)
{
    PBKY_LOCAL_THREAD_TEST test=Context;
    LONG count=InterlockedIncrement(&test->DrainCount);
    NTSTATUS status=STATUS_SUCCESS;
    /* Guaranteed nonblocking: no waits, allocation, firmware or hardware IO.
     * Two synthetic budget slices model 'more work' and its immediate retry. */
    *Reschedule=(count==2);
    if(PsGetCurrentThreadId()==test->CallerThread)
        InterlockedExchange(&test->WrongThread,1);
    if(count==1)
        status=BkyTeeEventSignalThread(&test->Events,BKY_LOCAL_GENERATION,BKY_LOCAL_THREAD);
    else if(count!=2 && count!=3)
        status=STATUS_DEVICE_PROTOCOL_ERROR;
    InterlockedExchange(&test->DrainStatus,(LONG)status);
    if(count==1 || count>=3)
        KeSetEvent(&test->DrainDone,IO_NO_INCREMENT,FALSE);
    return status;
}

static NTSTATUS
BkyLocalWait(KEVENT *Event)
{
    LARGE_INTEGER interval;
    NTSTATUS status;
    interval.QuadPart=-((LONGLONG)BKY_LOCAL_WAIT_MS*10000);
    status=KeWaitForSingleObject(Event,Executive,KernelMode,FALSE,&interval);
    /* STATUS_TIMEOUT is positive and is never a successful test completion. */
    return status==STATUS_SUCCESS?STATUS_SUCCESS:
        (NT_SUCCESS(status)?STATUS_DEVICE_PROTOCOL_ERROR:status);
}

static NTSTATUS
BkyLocalObserveKey(PBKY_TEE_EVENTS Events,BKY_TEE_EVENT_TOKEN Token,
    BKY_TEE_EVENT_KEY Expected)
{
    BKY_TEE_EVENT_KEY observed={0};
    NTSTATUS status=BkyTeeEventWaitKeyed(Events,Token,BKY_LOCAL_WAIT_MS,&observed);
    if(status!=STATUS_SUCCESS)
        return NT_SUCCESS(status)?STATUS_DEVICE_PROTOCOL_ERROR:status;
    if(observed.Generation!=Expected.Generation || observed.Sequence!=Expected.Sequence ||
       observed.Thread!=Expected.Thread)return STATUS_DEVICE_PROTOCOL_ERROR;
    return STATUS_SUCCESS;
}

struct bky_audio_local_test_result
BkyAudioRunLocalTest(VOID)
{
    struct bky_audio_local_test_result result={STATUS_INVALID_DEVICE_STATE,0};
    PBKY_TEE_PAGES pages=NULL;
    PBKY_LOCAL_THREAD_TEST test=NULL;
    BKY_TEE_EVENT_TOKEN token;
    BKY_TEE_EVENT_KEY key={BKY_LOCAL_GENERATION,1,BKY_LOCAL_THREAD};
    BOOLEAN eventRegistered=FALSE,pumpStarted=FALSE;
    NTSTATUS cleanupStatus;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL)return result;
    pages=ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(*pages),'mAyB');
    test=ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(*test),'tAyB');
    if(pages==NULL || test==NULL) {result.Status=STATUS_INSUFFICIENT_RESOURCES;goto cleanup;}
    result.Status=BkyTeePagesInitialize(pages);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    result.Status=BkyTeePagesAllocateLocal(pages);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    /* Allocation verifies contiguity of four local OS-owned blocks. Never
     * calls MarkRegistrationAttempt; no address is exposed to secure world. */
    result.Status=BkyTeePagesDisposeLocal(pages);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    result.PassedMask|=BKY_AUDIO_LOCAL_TEST_MEMORY;
    result.Status=BkyTeeEventsInitialize(&test->Events,BKY_LOCAL_GENERATION,&test->Tickets);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    result.Status=BkyTeeEventRegister(&test->Events,BKY_LOCAL_THREAD,&token);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    eventRegistered=TRUE;
    result.Status=BkyTeeEventSignalThread(&test->Events,BKY_LOCAL_GENERATION,BKY_LOCAL_THREAD);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    result.Status=BkyTeeEventWait(&test->Events,token,1);
    if(result.Status!=STATUS_SUCCESS)goto unexpected_status;
    result.Status=BkyTeeEventWait(&test->Events,token,1);
    if(result.Status!=STATUS_TIMEOUT)goto unexpected_status;
    result.Status=BkyTeeEventUnregister(&test->Events,token);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    eventRegistered=FALSE;
    result.PassedMask|=BKY_AUDIO_LOCAL_TEST_EVENTS;

    result.Status=BkyTeeEventRegisterKeyed(&test->Events,key,&token);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    eventRegistered=TRUE;
    /* Explicit early signal, BEFORE any worker or wait: sticky event semantics. */
    result.Status=BkyTeeEventSignalThread(&test->Events,key.Generation,key.Thread);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    result.Status=BkyLocalObserveKey(&test->Events,token,key);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    {
        BKY_TEE_EVENT_KEY sentinel={77,88,99};
        result.Status=BkyTeeEventWaitKeyed(&test->Events,token,1,&sentinel);
        if(result.Status!=STATUS_TIMEOUT || sentinel.Generation!=77 ||
           sentinel.Sequence!=88 || sentinel.Thread!=99)goto unexpected_status;
    }
    result.PassedMask|=BKY_AUDIO_LOCAL_TEST_KEYED_EVENTS;

    test->CallerThread=PsGetCurrentThreadId();
    KeInitializeEvent(&test->DrainDone,SynchronizationEvent,FALSE);
    result.Status=BkyTeePumpInitialize(&test->Pump);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    result.Status=BkyTeePumpStart(&test->Pump,test,BkyLocalDrain);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    pumpStarted=TRUE;
    result.Status=BkyTeePumpQueue(&test->Pump);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    /* Real cross-thread pump wake signals the keyed LOCAL event. The separate
     * handshake proves the callback finished its first slice before phase 2. */
    result.Status=BkyLocalObserveKey(&test->Events,token,key);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    result.Status=BkyLocalWait(&test->DrainDone);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    if(InterlockedCompareExchange(&test->DrainCount,0,0)!=1 ||
       InterlockedCompareExchange(&test->WrongThread,0,0)!=0 ||
       InterlockedCompareExchange(&test->DrainStatus,0,0)!=STATUS_SUCCESS) {
        result.Status=STATUS_DEVICE_PROTOCOL_ERROR;goto cleanup;
    }
    result.PassedMask|=BKY_AUDIO_LOCAL_TEST_PUMP_WAKE;
    result.Status=BkyTeePumpQueue(&test->Pump);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    /* Exactly one external Queue for two callback budget slices. No sleeps,
     * timing assumptions or callback-side waits are used for correctness. */
    result.Status=BkyLocalWait(&test->DrainDone);
    if(!NT_SUCCESS(result.Status))goto cleanup;
    if(InterlockedCompareExchange(&test->DrainCount,0,0)!=3 ||
       InterlockedCompareExchange(&test->WrongThread,0,0)!=0 ||
       InterlockedCompareExchange(&test->DrainStatus,0,0)!=STATUS_SUCCESS) {
        result.Status=STATUS_DEVICE_PROTOCOL_ERROR;goto cleanup;
    }
    result.PassedMask|=BKY_AUDIO_LOCAL_TEST_PUMP_RESCHEDULE;
    result.Status=STATUS_SUCCESS;
    goto cleanup;
unexpected_status:
    if(NT_SUCCESS(result.Status))result.Status=STATUS_DEVICE_PROTOCOL_ERROR;
cleanup:
    if(pumpStarted) {
        /* Stop must non-alertably JOIN, with no timeout. This local callback
         * cannot block. If the API unexpectedly fails, retain ALL state and
         * execution here; returning DriverEntry failure could unload live code.
         * Do not turn a failed join into a resource leak plus unsafe unload. */
        do {
            cleanupStatus=BkyTeePumpStop(&test->Pump);
            if(cleanupStatus!=STATUS_SUCCESS) {
                LARGE_INTEGER backoff;
                result.Status=STATUS_DEVICE_PROTOCOL_ERROR;
                /* Exceptional failure preservation, NOT a test handshake or
                 * correctness sleep. Avoid spinning while refusing unload. */
                backoff.QuadPart=-100000; /* 10 ms, nonalertable */
                (VOID)KeDelayExecutionThread(KernelMode,FALSE,&backoff);
            }
        } while(cleanupStatus!=STATUS_SUCCESS);
        if(result.Status==STATUS_SUCCESS)
            result.PassedMask|=BKY_AUDIO_LOCAL_TEST_PUMP_JOIN;
    }
    if(eventRegistered) {
        cleanupStatus=BkyTeeEventUnregister(&test->Events,token);
        if(!NT_SUCCESS(cleanupStatus)) {
            result.Status=cleanupStatus;
            /* Preserve registry storage if a surprise waiter still owns it. */
            test=NULL;
        }
    }
    if(pages!=NULL && pages->Initialized) {
        cleanupStatus=BkyTeePagesDisposeLocal(pages);
        if(!NT_SUCCESS(cleanupStatus)) {
            /* No registration exists here; nevertheless never free a descriptor
             * that unexpectedly refuses local disposal. */
            result.Status=cleanupStatus;pages=NULL;
        }
    }
    if(test!=NULL)ExFreePoolWithTag(test,'tAyB');
    if(pages!=NULL)ExFreePoolWithTag(pages,'mAyB');
    if(result.Status==STATUS_SUCCESS && result.PassedMask!=BKY_AUDIO_LOCAL_TEST_EXPECTED_MASK)
        result.Status=STATUS_DEVICE_PROTOCOL_ERROR;
    return result;
}

NTSTATUS
BkyAudioRecordLocalTest(WDFDRIVER Driver,const struct bky_audio_local_test_result *Result)
{
    WDFKEY key;
    NTSTATUS status;
    UNICODE_STRING name;
    if(Result==NULL)return STATUS_INVALID_PARAMETER;
    status=WdfDriverOpenParametersRegistryKey(Driver,KEY_SET_VALUE,WDF_NO_OBJECT_ATTRIBUTES,&key);
    if(!NT_SUCCESS(status))return status;
#define STORE_VALUE(Literal,Value) \
    RtlInitUnicodeString(&name,Literal); \
    status=WdfRegistryAssignULong(key,&name,(ULONG)(Value)); \
    if(!NT_SUCCESS(status))goto done
    /* Readers must require Complete==1 AND version/status/exact expected mask.
     * Any failed payload write leaves Complete==0, never a partial success.
     * Open/initial-clear failure cannot invalidate an older run's marker; the
     * returned registry error is authoritative, not evidence of a fresh run. */
    STORE_VALUE(L"LocalTestComplete",0);
    STORE_VALUE(L"LocalTestVersion",BKY_AUDIO_LOCAL_TEST_VERSION);
    STORE_VALUE(L"LocalTestMask",Result->PassedMask);
    STORE_VALUE(L"LocalTestExpectedMask",BKY_AUDIO_LOCAL_TEST_EXPECTED_MASK);
    STORE_VALUE(L"LocalTestStatus",Result->Status);
    STORE_VALUE(L"SecureCallsEnabled",0);
    STORE_VALUE(L"DspLoadAttempted",0);
    STORE_VALUE(L"AudioEndpointsEnabled",0);
    STORE_VALUE(L"MmioMapped",0);
    STORE_VALUE(L"IrqConnected",0);
    STORE_VALUE(L"LocalTestComplete",1);
#undef STORE_VALUE
done:
    WdfRegistryClose(key);return status;
}
