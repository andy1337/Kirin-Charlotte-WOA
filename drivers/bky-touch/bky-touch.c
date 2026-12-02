/* SPDX-License-Identifier: MIT
 * Experimental BKY-W20N board-specific THP transport and VHF source.
 * Uses ACPI resources, bounded PIO and inherited panel power/reset/pinmux.
 * No generic SPI/GPIO provider, DMA, IRQ programming or flash writes.
 */
#include <ntddk.h>
#include <wdf.h>
#include <hidport.h>
#include <vhf.h>
#include "spi-v500-pio.h"
#include "nb1-experimental.h"
#include "touch-tracker.h"
#include "touch-report.h"

#ifndef BKY_TOUCH_EXPERIMENTAL_INPUT
#define BKY_TOUCH_EXPERIMENTAL_INPUT 0
#endif
#define TRACE(...) DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "BKYTOUCH: " __VA_ARGS__)
#define BANKS 7
#define BKY_TOUCH_POLL_MS 20
#define BKY_TOUCH_CAPTURE_SLOTS 32
/* A bounded RAM-only history makes idle false contacts diagnosable without
 * stopping acquisition at every frame. No file or peripheral writes. */
typedef struct {
    ULONG Sequence,Frame,IrqSource,Valid,Contacts,Errors;
    ULONGLONG TimeUs;
    UCHAR Raw[5103];
} BKY_CAPTURE;
BKY_CAPTURE BkyTouchCapture[BKY_TOUCH_CAPTURE_SLOTS];
static ULONG CaptureSequence;
static const ULONG Bases[BANKS] = {
    0xfb21f000, 0xfb21b000, 0xfb22a000, 0xfb22e000,
    0xefb06000, 0xfb228000, 0xff7cb000
};
typedef struct {
    WDFDEVICE Device;
    WDFTIMER Timer;
    WDFWORKITEM Work;
    volatile LONG Running, Queued;
    PUCHAR Bank[BANKS];
    VHFHANDLE Vhf;
    BOOLEAN Started;
    ULONG Frames, Errors, LastCrc, ValidFrames;
    ULONGLONG LastGood,LastFrameUs;
    ULONG MaximumFrameGapUs,MaximumWorkerUs;
    UCHAR Tx[5103], Rx[5103];
    struct bky_nb1_workspace DecodeWork;
    struct bky_nb1_contacts Contacts;
    struct bky_touch_tracker Tracker;
} BKY_CONTEXT;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(BKY_CONTEXT, BkyContext)
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD BkyAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE BkyPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE BkyRelease;
EVT_WDF_DEVICE_D0_ENTRY BkyD0Entry;
EVT_WDF_DEVICE_D0_EXIT BkyD0Exit;
EVT_WDF_TIMER BkyTimer;
EVT_WDF_WORKITEM BkyWork;
EVT_WDF_OBJECT_CONTEXT_CLEANUP BkyCleanup;
EVT_VHF_ASYNC_OPERATION BkyFeature;

/* Development identity for this source only, not a USB VID/PID allocation. */
static WCHAR VhfHardwareIds[]=L"BKY\\NB1_TOUCH_VHF\0";

static ULONG Read(BKY_CONTEXT *c, ULONG addr) {
    for (ULONG i=0; i<BANKS; ++i)
        if (addr >= Bases[i] && addr - Bases[i] < 0x1000)
            return READ_REGISTER_ULONG((PULONG)(c->Bank[i] + addr - Bases[i]));
    NT_ASSERT(FALSE); return ~0U;
}
static void Write(BKY_CONTEXT *c, ULONG addr, ULONG value) {
    /* Exact writes, never a generic GPIO/clock/PMIC register interface. */
    NT_ASSERT(addr == 0xfb22a000 || addr == 0xff7cb024 || addr == 0xff7cb028 ||
        addr == 0xfb21f000 || addr == 0xfb21f004 || addr == 0xfb21f008 ||
        addr == 0xfb21f00c || addr == 0xfb21f010 || addr == 0xfb21f014);
    for (ULONG i=0; i<BANKS; ++i)
        if (addr >= Bases[i] && addr - Bases[i] < 0x1000) {
            WRITE_REGISTER_ULONG((PULONG)(c->Bank[i] + addr - Bases[i]), value);
            return;
        }
    NT_ASSERT(FALSE);
}
static unsigned int SpiRead(void *c, unsigned int o) { return Read(c, 0xfb21f000 + o); }
static void SpiWrite(void *c, unsigned int o, unsigned int v) { Write(c, 0xfb21f000 + o, v); }
static unsigned long long NowUs(void *c) {
    ULONG64 qpc;
    UNREFERENCED_PARAMETER(c);
    /* Use a precise monotonic clock for acquisition and HID scan time.
     * Tick-granularity timestamps can repeat across consecutive samples,
     * corrupt velocity estimates and quantize the HID scan-time field. */
    return KeQueryInterruptTimePrecise(&qpc)/10;
}

static NTSTATUS Frame(BKY_CONTEXT *c) {
    ULONG cs, csr, cr, en, fifo, mask, sr, lock;
    struct bky_spi_progress progress = {0};
    struct bky_spi_io io = {c, SpiRead, SpiWrite, NowUs};
    enum bky_spi_result result;
    if (!(Read(c,0xfb21b1b8)&1024) || (Read(c,0xfb21b2a8)&0xdf80)!=0x4980 ||
        Read(c,0xfb228724)!=4 || Read(c,0xfb228728)!=4 || Read(c,0xfb22872c)!=4 ||
        Read(c,0xfb228730)!=0 || !(Read(c,0xfb22a04c)&16) ||
        !(Read(c,0xefb060dc)&1)) return STATUS_DEVICE_CONFIGURATION_ERROR;
    if (((Read(c,0xff7cb02c)>>12)&15)!=0) return STATUS_DEVICE_BUSY;
    lock = 0;
    for (ULONG i=0; i<100; ++i) {
        Write(c,0xff7cb024,0x3000);
        lock = (Read(c,0xff7cb02c)>>12)&15;
        if (lock==3) break;
        KeStallExecutionProcessor(1);
    }
    if (lock!=3) return STATUS_DEVICE_BUSY;
    sr = Read(c,0xfb21f01c); en=Read(c,0xfb21f008);
    if (Read(c,0xfb21ffe0)!=0x2600 || (sr&0x15)!=1 || en!=0 ||
        (Read(c,0xfb21f020)&1)) {
        Write(c,0xff7cb028,0x3000);
        return STATUS_DEVICE_NOT_READY;
    }
    cs=Read(c,0xfb22a0dc)&0x20000; csr=Read(c,0xfb21f000);
    cr=Read(c,0xfb21f004); fifo=Read(c,0xfb21f00c); mask=Read(c,0xfb21f010);
    Write(c,0xfb22a000,0x20002); KeStallExecutionProcessor(1);
    Write(c,0xfb21f010,0x3ff); Write(c,0xfb21f000,0);
    Write(c,0xfb21f004,0x700040); Write(c,0xfb21f008,1);
    RtlZeroMemory(c->Tx,sizeof(c->Tx)); c->Tx[0]=0x20;
    Write(c,0xfb22a000,0x20000); KeStallExecutionProcessor(1);
    result=bky_spi_pio(&io,c->Tx,c->Rx,sizeof(c->Rx),100000,&progress);
    Write(c,0xfb22a000,0x20002); KeStallExecutionProcessor(1);
    Write(c,0xfb21f008,0);
    for (ULONG i=0;i<256 && (Read(c,0xfb21f01c)&4);++i) (void)Read(c,0xfb21f018);
    Write(c,0xfb21f000,csr); Write(c,0xfb21f004,cr);
    Write(c,0xfb21f00c,fifo); Write(c,0xfb21f010,mask); Write(c,0xfb21f008,en);
    Write(c,0xfb22a000,0x20000|(cs?2:0)); Write(c,0xff7cb028,0x3000);
    if (result!=BKY_SPI_OK) {
        if (c->Errors<4) TRACE("PIO result=%u tx=%u rx=%u sr=%x ris=%x\n",result,progress.sent,progress.received,progress.status,progress.raw_interrupt);
        return STATUS_IO_TIMEOUT;
    }
    return STATUS_SUCCESS;
}

static void Report(BKY_CONTEXT *c, BOOLEAN release) {
    UCHAR bytes[BKY_TOUCH_REPORT_BYTES];
    struct bky_touch_tracker trial=c->Tracker;
    HID_XFER_PACKET p={bytes,sizeof(bytes),1};
    NTSTATUS status;
    if (!c->Started) return;
    if (release) bky_touch_release(&trial,NowUs(c),bytes);
    else bky_touch_update(&trial,&c->Contacts,NowUs(c),bytes);
    if (!bytes[sizeof(bytes)-1]) return;
    status=VhfReadReportSubmit(c->Vhf,&p);
    if (NT_SUCCESS(status)) {
        for (ULONG i=0;i<BKY_TOUCH_CONTACTS;i++) {
            if (c->Tracker.slot[i].active!=trial.slot[i].active)
                TRACE("contact id=%u down=%u xy=%u,%u frame=%u\n",trial.slot[i].id,trial.slot[i].active,
                    trial.slot[i].x,trial.slot[i].y,c->Frames);
        }
        c->Tracker=trial;
    }
    else TRACE("submit failed %x\n",status);
}
void BkyWork(WDFWORKITEM item) {
    BKY_CONTEXT *c=BkyContext(WdfWorkItemGetParentObject(item));
    NTSTATUS status; ULONGLONG began=NowUs(c);
    if (!InterlockedCompareExchange(&c->Running,0,0)) goto done;
    c->Contacts.valid=0;
    status=Frame(c);
    if (!NT_SUCCESS(status)) {
        if (++c->Errors<=4) TRACE("frame failed %x\n",status);
    } else {
        ++c->Frames;
        if (c->LastFrameUs && began>=c->LastFrameUs) {
            ULONGLONG gap=began-c->LastFrameUs;
            if (gap>c->MaximumFrameGapUs) c->MaximumFrameGapUs=(ULONG)(gap>MAXULONG ? MAXULONG : gap);
        }
        c->LastFrameUs=began;
        bky_nb1_decode_contacts(c->Rx,sizeof(c->Rx),&c->DecodeWork,&c->Contacts);
        {
            ULONG sequence=++CaptureSequence;
            BKY_CAPTURE *capture=&BkyTouchCapture[(sequence-1)%BKY_TOUCH_CAPTURE_SLOTS];
            capture->Sequence=0;
            capture->Frame=c->Frames;
            capture->IrqSource=Read(c,0xfb22e0dc);
            capture->Valid=c->Contacts.valid;
            capture->Contacts=c->Contacts.count;
            capture->Errors=c->Errors;
            capture->TimeUs=NowUs(c);
            RtlCopyMemory(capture->Raw,c->Rx,sizeof(capture->Raw));
            KeMemoryBarrier();
            InterlockedExchange((volatile LONG *)&capture->Sequence,(LONG)sequence);
        }
        if (c->Contacts.valid) { ++c->ValidFrames; c->LastGood=NowUs(c); }
        if (c->Frames<=3 || c->Frames%250==0) {
            ULONG hash=2166136261U;
            for (ULONG i=0;i<sizeof(c->Rx);++i) hash=(hash^c->Rx[i])*16777619U;
            c->LastCrc=hash; /* Diagnostic FNV-1a fingerprint, not CRC32. */
            TRACE("frame=%u header=%02x%02x%02x%02x%02x%02x accepted=%u contacts=%u components=%u rejected=%u overflow=%u valid=%u errors=%u fnv=%08x\n",
                c->Frames,c->Rx[0],c->Rx[1],c->Rx[2],c->Rx[3],c->Rx[4],c->Rx[5],
                c->Contacts.valid,c->Contacts.count,c->Contacts.components,c->Contacts.rejected,c->Contacts.overflow,c->ValidFrames,c->Errors,hash);
            TRACE("cadence frame=%u max-gap-us=%u max-worker-us=%u period-ms=%u\n",c->Frames,c->MaximumFrameGapUs,c->MaximumWorkerUs,BKY_TOUCH_POLL_MS);
            c->MaximumFrameGapUs=c->MaximumWorkerUs=0;
        }
    }
    if (BKY_TOUCH_EXPERIMENTAL_INPUT) Report(c,FALSE);
done:
    {
        ULONGLONG elapsed=NowUs(c)-began;
        if (elapsed>c->MaximumWorkerUs) c->MaximumWorkerUs=(ULONG)(elapsed>MAXULONG ? MAXULONG : elapsed);
    }
    InterlockedExchange(&c->Queued,0);
}
void BkyTimer(WDFTIMER timer) {
    BKY_CONTEXT *c=BkyContext(WdfTimerGetParentObject(timer));
    if (InterlockedCompareExchange(&c->Running,0,0) &&
        InterlockedCompareExchange(&c->Queued,1,0)==0) WdfWorkItemEnqueue(c->Work);
}
void BkyFeature(PVOID context,VHFOPERATIONHANDLE op,PVOID operation,PHID_XFER_PACKET p) {
    NTSTATUS status=STATUS_NOT_SUPPORTED;
    UNREFERENCED_PARAMETER(context); UNREFERENCED_PARAMETER(operation);
    if (p->reportId==2 && p->reportBufferLen>=2) {
        p->reportBuffer[0]=2; p->reportBuffer[1]=BKY_TOUCH_CONTACTS; status=STATUS_SUCCESS;
    }
    VhfAsyncOperationComplete(op,status);
}
NTSTATUS BkyPrepare(WDFDEVICE device,WDFCMRESLIST raw,WDFCMRESLIST translated) {
    BKY_CONTEXT *c=BkyContext(device);
    UNREFERENCED_PARAMETER(raw);
    for (ULONG i=0;i<WdfCmResourceListGetCount(translated);++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r=WdfCmResourceListGetDescriptor(translated,i);
        if (!r || r->Type!=CmResourceTypeMemory || r->u.Memory.Length!=0x1000) continue;
        for (ULONG b=0;b<BANKS;++b) if (r->u.Memory.Start.QuadPart==Bases[b]) {
            if (c->Bank[b]) return STATUS_DEVICE_CONFIGURATION_ERROR;
            c->Bank[b]=MmMapIoSpaceEx(r->u.Memory.Start,0x1000,PAGE_READWRITE|PAGE_NOCACHE);
            if (!c->Bank[b]) return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    for (ULONG b=0;b<BANKS;++b) if (!c->Bank[b]) return STATUS_DEVICE_CONFIGURATION_ERROR;
    TRACE("mapped seven ACPI resources; input=%u\n",BKY_TOUCH_EXPERIMENTAL_INPUT);
    return STATUS_SUCCESS;
}
NTSTATUS BkyRelease(WDFDEVICE device,WDFCMRESLIST resources) {
    BKY_CONTEXT *c=BkyContext(device); UNREFERENCED_PARAMETER(resources);
    for (ULONG b=0;b<BANKS;++b) if (c->Bank[b]) {
        MmUnmapIoSpace(c->Bank[b],0x1000); c->Bank[b]=NULL;
    }
    return STATUS_SUCCESS;
}
NTSTATUS BkyD0Entry(WDFDEVICE device,WDF_POWER_DEVICE_STATE previous) {
    BKY_CONTEXT *c=BkyContext(device); NTSTATUS status;
    UNREFERENCED_PARAMETER(previous);
    if (BKY_TOUCH_EXPERIMENTAL_INPUT && !c->Started) {
        status=VhfStart(c->Vhf);
        TRACE("VhfStart %x\n",status);
        if (!NT_SUCCESS(status)) return status;
        c->Started=TRUE;
    }
    c->LastGood=NowUs(c); InterlockedExchange(&c->Running,1);
    c->LastFrameUs=0;
    c->MaximumFrameGapUs=c->MaximumWorkerUs=0;
    WdfTimerStart(c->Timer,WDF_REL_TIMEOUT_IN_MS(BKY_TOUCH_POLL_MS));
    return STATUS_SUCCESS;
}
NTSTATUS BkyD0Exit(WDFDEVICE device,WDF_POWER_DEVICE_STATE next) {
    BKY_CONTEXT *c=BkyContext(device); UNREFERENCED_PARAMETER(next);
    InterlockedExchange(&c->Running,0); WdfTimerStop(c->Timer,TRUE); WdfWorkItemFlush(c->Work);
    Report(c,TRUE);
    return STATUS_SUCCESS;
}
void BkyCleanup(WDFOBJECT object) {
    BKY_CONTEXT *c=BkyContext(object);
    if (c->Vhf) { VhfDelete(c->Vhf,TRUE); c->Vhf=NULL; }
}
NTSTATUS BkyAdd(WDFDRIVER driver,PWDFDEVICE_INIT init) {
    WDF_PNPPOWER_EVENT_CALLBACKS pnp; WDF_OBJECT_ATTRIBUTES attr;
    WDF_TIMER_CONFIG timer; WDF_WORKITEM_CONFIG work;
    WDFDEVICE device; BKY_CONTEXT *c; NTSTATUS status; VHF_CONFIG vhf;
    UNREFERENCED_PARAMETER(driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware=BkyPrepare; pnp.EvtDeviceReleaseHardware=BkyRelease;
    pnp.EvtDeviceD0Entry=BkyD0Entry; pnp.EvtDeviceD0Exit=BkyD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(init,&pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr,BKY_CONTEXT);
    attr.ExecutionLevel=WdfExecutionLevelPassive; attr.EvtCleanupCallback=BkyCleanup;
    status=WdfDeviceCreate(&init,&attr,&device); if (!NT_SUCCESS(status)) return status;
    c=BkyContext(device); c->Device=device;
    TRACE("capture-ring=%p stride=%u slots=%u poll-ms=%u\n",BkyTouchCapture,(ULONG)sizeof(BKY_CAPTURE),BKY_TOUCH_CAPTURE_SLOTS,BKY_TOUCH_POLL_MS);
    WDF_WORKITEM_CONFIG_INIT(&work,BkyWork); work.AutomaticSerialization=FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&attr); attr.ParentObject=device;
    status=WdfWorkItemCreate(&work,&attr,&c->Work); if (!NT_SUCCESS(status)) return status;
    WDF_TIMER_CONFIG_INIT_PERIODIC(&timer,BkyTimer,BKY_TOUCH_POLL_MS); timer.AutomaticSerialization=FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&attr); attr.ParentObject=device;
    attr.ExecutionLevel=WdfExecutionLevelDispatch;
    status=WdfTimerCreate(&timer,&attr,&c->Timer); if (!NT_SUCCESS(status)) return status;
    VHF_CONFIG_INIT(&vhf,WdfDeviceWdmGetDeviceObject(device),sizeof(BkyTouchDescriptor),(PUCHAR)BkyTouchDescriptor);
    vhf.VhfClientContext=c; vhf.EvtVhfAsyncOperationGetFeature=BkyFeature;
    vhf.HardwareIDs=VhfHardwareIds; vhf.HardwareIDsLength=sizeof(VhfHardwareIds);
    status=VhfCreate(&vhf,&c->Vhf); TRACE("VhfCreate %x\n",status);
    return status;
}
NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING registry) {
    WDF_DRIVER_CONFIG config; WDF_DRIVER_CONFIG_INIT(&config,BkyAdd);
    TRACE("entry, ARM64 experimental input=%u\n",BKY_TOUCH_EXPERIMENTAL_INPUT);
    return WdfDriverCreate(driver,registry,WDF_NO_OBJECT_ATTRIBUTES,&config,WDF_NO_HANDLE);
}
