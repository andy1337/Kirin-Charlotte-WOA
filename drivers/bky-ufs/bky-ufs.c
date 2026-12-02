/* SPDX-License-Identifier: MIT
 * Storport bring-up miniport. Optional read-only LUN, no CDB passthrough.
 * Windows-owned noncached DMA, single slot, inherited UEFI-stopped controller.
 */
#include <ntddk.h>
#include <storport.h>
#include <aux_klib.h>
#include "hufs-probe.h"
#include "hufs-scsi.h"
#include "hufs-request.h"

#ifndef BKY_UFS_ENABLE_READ_PROBE
#define BKY_UFS_ENABLE_READ_PROBE 0
#endif
#ifndef BKY_UFS_ENABLE_READONLY_DISK
#define BKY_UFS_ENABLE_READONLY_DISK 0
#endif
#ifndef BKY_UFS_SCRATCH_MODE
#define BKY_UFS_SCRATCH_MODE 0
#endif
#ifndef BKY_UFS_PARTITION_POLICY
#define BKY_UFS_PARTITION_POLICY 0
#endif
#define TRACE(...) DbgPrintEx(DPFLTR_IHVDRIVER_ID,DPFLTR_ERROR_LEVEL,"BKYUFS: " __VA_ARGS__)
typedef struct {
    PUCHAR Host;
    struct bky_ufs_probe_state Probe;
    BOOLEAN Probed;
    BOOLEAN Ready,Stopping;
    PSCSI_REQUEST_BLOCK volatile Active;
    struct bky_ufs_request Request;
    PVOID CompletionTimer;
    volatile LONG TimerCallbacks;
    ULONGLONG Deadline;
    ULONG Reads,Requests;
    ULONG Writes,Flushes,CachedReads,DeniedWrites,Operation;
    ULONGLONG ReadBytes,WriteBytes;
    ULONG TimerCompletions,TimerFallbacks;
    PUCHAR Policy;
    UCHAR Tag;
} BKY_UFS_ADAPTER;
static const char *ProbeNames[]={"NOP","CAPACITY16","GPT-LBA1"};
DRIVER_INITIALIZE DriverEntry;
HW_FIND_ADAPTER BkyUfsFind;
HW_INITIALIZE BkyUfsInitialize;
HW_PASSIVE_INITIALIZE_ROUTINE BkyUfsPassive;
HW_STARTIO BkyUfsStartIo;
HW_INTERRUPT BkyUfsInterrupt;
HW_RESET_BUS BkyUfsResetBus;
HW_ADAPTER_CONTROL BkyUfsControl;
HW_TIMER BkyUfsTimer;
HW_TIMER_EX BkyUfsHighResolutionTimer;
STOR_SYNCHRONIZED_ACCESS BkyUfsSynchronizedTimer;
static VOID BkyUfsService(BKY_UFS_ADAPTER *a);

#if BKY_UFS_SCRATCH_MODE
static int ScratchCommand(BKY_UFS_ADAPTER *a,enum bky_ufs_probe command,UCHAR tag,const char *name) {
    int result=bky_ufs_probe_run(&a->Probe,command,tag);
    TRACE("scratch stage=%s result=%d OCS=%u restored=%u faulted=%u\n",
          name,result,a->Probe.ocs,a->Probe.restored,a->Probe.faulted);
    return result;
}
static BOOLEAN ScratchTest(BKY_UFS_ADAPTER *a) {
    if (ScratchCommand(a,BKY_UFS_SUPER_ENTRY,0x73,"GPT_ENTRY")) return FALSE;
    if (!bky_ufs_super_scratch_allowed(a->Probe.memory+8192)) {
        TRACE("scratch guard rejected GPT entry page; no media write\n");return FALSE;
    }
    a->Probe.scratch_authorized=1;
    TRACE("scratch guard=1 physical-lun=3 lba=%llu bytes=4096 mode=%u\n",
          BKY_UFS_SCRATCH_LBA,BKY_UFS_SCRATCH_MODE);
    if (ScratchCommand(a,BKY_UFS_SCRATCH_READ,0x74,"READ_BEFORE")) return FALSE;
    TRACE("scratch before crc=%08x pattern-match=%u\n",bky_ufs_crc32(a->Probe.memory+8192,4096),
          bky_ufs_scratch_matches(a->Probe.memory+8192));
#if BKY_UFS_SCRATCH_MODE == 1
    if (ScratchCommand(a,BKY_UFS_SCRATCH_WRITE,0x75,"WRITE10")) return FALSE;
    if (ScratchCommand(a,BKY_UFS_SCRATCH_FLUSH,0x76,"SYNC_CACHE10")) return FALSE;
    if (ScratchCommand(a,BKY_UFS_SCRATCH_READ,0x77,"READ_AFTER")) return FALSE;
#endif
    int match=bky_ufs_scratch_matches(a->Probe.memory+8192);
    TRACE("scratch complete mode=%u match=%u crc=%08x write-submitted=%u\n",
          BKY_UFS_SCRATCH_MODE,match,bky_ufs_crc32(a->Probe.memory+8192,4096),a->Probe.scratch_written);
    return match?TRUE:FALSE;
}
#endif

static uint32_t Read(void *context,uint32_t offset) {
    BKY_UFS_ADAPTER *a=context;
    return StorPortReadRegisterUlong(a,(PULONG)(a->Host+offset));
}
static void Write(void *context,uint32_t offset,uint32_t value) {
    BKY_UFS_ADAPTER *a=context;
    NT_ASSERT(offset==0x50 || offset==0x54 || offset==0x58 || offset==0x60);
    if (a->Reads<4) TRACE("write off=%x value=%x\n",offset,value);
    StorPortWriteRegisterUlong(a,(PULONG)(a->Host+offset),value);
}
static int Delay(void *context,uint32_t us) {
    return StorPortDelayExecution(context,us)==STOR_STATUS_SUCCESS?0:-1;
}
static void Barrier(void *context) {
    UNREFERENCED_PARAMETER(context);
    KeMemoryBarrier();
}
_Use_decl_annotations_
ULONG BkyUfsFind(PVOID ext,PVOID ctx,PVOID bus,PCHAR args,
                PPORT_CONFIGURATION_INFORMATION c,PBOOLEAN again) {
    BKY_UFS_ADAPTER *a=ext;
    UNREFERENCED_PARAMETER(ctx);UNREFERENCED_PARAMETER(bus);UNREFERENCED_PARAMETER(args);
    *again=FALSE;
    TRACE("FindAdapter ranges=%u bus=%u type=%u\n",c->NumberOfAccessRanges,c->SystemIoBusNumber,c->AdapterInterfaceType);
    /* Map only the one ACPI-assigned host bank. SYSCTRL remains with touch;
       firmware _STA evaluates its read-only clock/reset guard before exposure. */
    if (c->NumberOfAccessRanges!=1 || !c->AccessRanges) return SP_RETURN_BAD_CONFIG;
    PACCESS_RANGE r=&(*c->AccessRanges)[0];
    if (r->RangeStart.QuadPart!=0xfa500000 || r->RangeLength!=0x80000 || !r->RangeInMemory)
        return SP_RETURN_BAD_CONFIG;
    if (a->Host || a->Probed) return SP_RETURN_BAD_CONFIG;
    a->Host=StorPortGetDeviceBase(a,c->AdapterInterfaceType,c->SystemIoBusNumber,
                                 r->RangeStart,r->RangeLength,FALSE);
    if (!a->Host) return SP_RETURN_ERROR;
    TRACE("snapshot CAP=%08x VER=%08x HCE=%08x HCS=%08x IE=%08x DBR=%08x RUN=%08x taskRUN=%08x base=%08x:%08x\n",
          Read(a,0),Read(a,8),Read(a,0x34),Read(a,0x30),Read(a,0x24),Read(a,0x58),
          Read(a,0x60),Read(a,0x80),Read(a,0x54),Read(a,0x50));
    c->MaximumTransferLength=BKY_UFS_MAX_TRANSFER;
    c->NumberOfPhysicalBreaks=BKY_UFS_MAX_TRANSFER/PAGE_SIZE+1;
    c->CachesData=TRUE;
    c->AlignmentMask=0;
    c->NumberOfBuses=1;
    c->MaximumNumberOfTargets=1;
    c->MaximumNumberOfLogicalUnits=1;
    c->MapBuffers=STOR_MAP_ALL_BUFFERS_INCLUDING_READ_WRITE;
    /* Storport owns these initialized TRUE flags. Clearing them makes its
       FindAdapter contract validation return DEVICE_CONFIGURATION_ERROR. */
    if (!c->NeedPhysicalAddresses || !c->TaggedQueuing || !c->ScatterGather || !c->Master)
        return SP_RETURN_BAD_CONFIG;
    c->AutoRequestSense=TRUE;
    c->Dma32BitAddresses=TRUE;
    c->Dma64BitAddresses=0;
    /* Single-channel half-duplex serializes StartIo, HwTimer and ResetBus.
       No HwBuildIo, no concurrent-channel performance opt-in, no ISR work. */
    c->SynchronizationModel=StorSynchronizeHalfDuplex;
    /* This high-resolution callback receives the timer object, not the
       miniport extension, as its first argument. Bind our extension explicitly
       in Context and use only that argument to find the request state. */
    ULONG timer=StorPortInitializeHighResolutionTimer(a,BkyUfsHighResolutionTimer,a,&a->CompletionTimer);
    if(timer!=STOR_STATUS_SUCCESS)a->CompletionTimer=NULL;
    TRACE("transfer-max=%u queue-depth=1 high-resolution-timer=%u status=%x\n",
          BKY_UFS_MAX_TRANSFER,a->CompletionTimer!=NULL,timer);
    TRACE("FindAdapter accepted probe=%u read-only-disk=%u\n",BKY_UFS_ENABLE_READ_PROBE,BKY_UFS_ENABLE_READONLY_DISK);
    return SP_RETURN_FOUND;
}
_Use_decl_annotations_
BOOLEAN BkyUfsPassive(PVOID ext) {
    BKY_UFS_ADAPTER *a=ext;
    TRACE("PassiveInitialize read-probe=%u irql=%u\n",BKY_UFS_ENABLE_READ_PROBE,KeGetCurrentIrql());
    if (a->Probed) return FALSE;
    a->Probed=TRUE;
#if BKY_UFS_PARTITION_POLICY
    ULONG returned=0;
    if (StorPortAllocatePool(a,BKY_POLICY_BYTES,0x50554642,(PVOID *)&a->Policy)!=STOR_STATUS_SUCCESS ||
        !a->Policy || !NT_SUCCESS(AuxKlibInitialize()) ||
        !NT_SUCCESS(AuxKlibGetSystemFirmwareTable(0x41435049,0x54504b42,a->Policy,BKY_POLICY_BYTES,&returned)) ||
        returned!=BKY_POLICY_BYTES || !bky_policy_validate(a->Policy)) {
        TRACE("boot partition policy unavailable/invalid; no disk or media access\n");return TRUE;
    }
    TRACE("boot partition policy valid count=%u model=%.16s serial=%.63s; GPT reads from memory only\n",
          bky_policy_get32(a->Policy+52),a->Policy+88,a->Policy+112);
#endif
#if BKY_UFS_ENABLE_READ_PROBE
    PHYSICAL_ADDRESS low,high,boundary,pa;
    ULONG status,length=0;
    PVOID memory=NULL;
    low.QuadPart=BKY_UFS_DMA_LOW;high.QuadPart=BKY_UFS_DMA_HIGH;boundary.QuadPart=0;
    status=StorPortAllocateContiguousMemorySpecifyCacheNode(a,BKY_UFS_DMA_BYTES,
                      low,high,boundary,MmNonCached,MM_ANY_NODE_OK,&memory);
    if (status!=STOR_STATUS_SUCCESS || !memory) {
        TRACE("DMA allocation failed status=%x; no MMIO writes\n",status);return TRUE;
    }
    pa=StorPortGetPhysicalAddress(a,NULL,memory,&length);
    TRACE("private noncached DMA va=%p pa=%llx bytes=%u\n",memory,pa.QuadPart,BKY_UFS_DMA_BYTES);
    if ((ULONGLONG)pa.QuadPart<BKY_UFS_DMA_LOW ||
        (ULONGLONG)pa.QuadPart>BKY_UFS_DMA_HIGH-(BKY_UFS_DMA_BYTES-1) || (pa.QuadPart&4095)) {
        TRACE("DMA address refused; no hardware submission\n");
        StorPortFreeContiguousMemorySpecifyCache(a,memory,BKY_UFS_DMA_BYTES,MmNonCached);
        return TRUE;
    }
    a->Probe.memory=memory;a->Probe.dma=(ULONGLONG)pa.QuadPart;
    a->Probe.io=(struct bky_ufs_io){a,Read,Write,Delay,Barrier};
    for (unsigned p=0;p<(a->Policy?2u:3u);p++) {
        int result=bky_ufs_probe_run(&a->Probe,(enum bky_ufs_probe)p,(UCHAR)(0x70+p));
        TRACE("probe=%s result=%d OCS=%u submitted=%u restored=%u faulted=%u\n",
              ProbeNames[p],result,a->Probe.ocs,a->Probe.submitted,a->Probe.restored,a->Probe.faulted);
        if (result) break;
        if (p==BKY_UFS_CAPACITY) {
            int match=bky_ufs_capacity_matches(a->Probe.memory+8192);
            TRACE("capacity match=%u expected blocks=125014016 block=4096\n",match);
            if (!match) break;
            if (a->Policy) a->Ready=BKY_UFS_ENABLE_READONLY_DISK;
        }
        if (p==BKY_UFS_GPT) {
            ULONG crc=bky_ufs_crc32(a->Probe.memory+8192,4096);
            TRACE("GPT crc=%08x expected=80a75bc9 match=%u signature=%.8s\n",crc,
                  crc==0x80a75bc9 && !memcmp(a->Probe.memory+8192,"EFI PART",8),a->Probe.memory+8192);
            if (crc==0x80a75bc9 && !memcmp(a->Probe.memory+8192,"EFI PART",8))
                a->Ready=BKY_UFS_ENABLE_READONLY_DISK;
        }
    }
    /* Deliberately retained for this diagnostic boot, including every fault.
       Never free/reuse memory after unresolved DMA. No unload support claimed. */
#endif
#if BKY_UFS_SCRATCH_MODE
    if (a->Ready && !ScratchTest(a)) a->Ready=FALSE;
#endif
    if(a->Ready && bky_ufs_enable_persistent(&a->Probe))a->Ready=FALSE;
    TRACE("initialization finished read-only-ready=%u scratch-mode=%u scratch-write-submitted=%u\n",
          a->Ready,BKY_UFS_SCRATCH_MODE,a->Probe.scratch_written);
    return TRUE;
}
_Use_decl_annotations_
BOOLEAN BkyUfsInitialize(PVOID ext) {
    TRACE("HwInitialize\n");
    return StorPortEnablePassiveInitialization(ext,BkyUfsPassive);
}
_Use_decl_annotations_
BOOLEAN BkyUfsStartIo(PVOID ext,PSCSI_REQUEST_BLOCK srb) {
    BKY_UFS_ADAPTER *a=ext;
    struct bky_scsi_plan p;
    if (!a->Ready || a->Stopping || srb->PathId || srb->TargetId || srb->Lun) {
        srb->SrbStatus=SRB_STATUS_NO_DEVICE;srb->DataTransferLength=0;
        StorPortNotification(RequestComplete,ext,srb);return TRUE;
    }
    /* Storport may submit more than one SRB; only an unstarted one may BUSY.
       Never overwrite a pending list or retain an SRB after RequestComplete. */
    if (a->Active) {
        srb->SrbStatus=SRB_STATUS_BUSY;
        StorPortNotification(RequestComplete,ext,srb);return TRUE;
    }
    a->Requests++;
    if (srb->Function!=SRB_FUNCTION_EXECUTE_SCSI &&
        !(a->Policy && (srb->Function==SRB_FUNCTION_FLUSH || srb->Function==SRB_FUNCTION_SHUTDOWN))) {
        srb->SrbStatus=SRB_STATUS_INVALID_REQUEST;srb->DataTransferLength=0;
        StorPortNotification(RequestComplete,ext,srb);return TRUE;
    }
    if (a->Policy && (srb->Function==SRB_FUNCTION_FLUSH || srb->Function==SRB_FUNCTION_SHUTDOWN)) {
        RtlZeroMemory(&p,sizeof(p));p.kind=BKY_SCSI_FLUSH;
    } else if (a->Policy) bky_scsi_plan_policy(srb->Cdb,srb->CdbLength,srb->DataTransferLength,a->Policy,&p);
    else bky_scsi_plan(srb->Cdb,srb->CdbLength,srb->DataTransferLength,&p);
    if (srb->Function==SRB_FUNCTION_EXECUTE_SCSI && (srb->SrbFlags&SRB_FLAGS_DATA_OUT) && p.kind!=BKY_SCSI_WRITE) {
        p.kind=BKY_SCSI_SENSE;p.key=7;p.asc=0x27;p.length=0;
    }
    if (p.kind==BKY_SCSI_WRITE && (!(srb->SrbFlags&SRB_FLAGS_DATA_OUT) || (srb->SrbFlags&SRB_FLAGS_DATA_IN))) {
        p.kind=BKY_SCSI_SENSE;p.key=5;p.asc=0x24;p.length=0;
    }
    if (a->Requests<=80) TRACE("SRB op=%02x cdb=%u bytes=%u plan=%u len=%u lba=%llu sense=%x/%x\n",
        srb->Cdb[0],srb->CdbLength,srb->DataTransferLength,p.kind,p.length,p.lba,p.key,p.asc);
    srb->ScsiStatus=SCSISTAT_GOOD;
    if (p.kind==BKY_SCSI_SENSE) {
        if(p.key==7 && ++a->DeniedWrites<=16) TRACE("write denied op=%02x lba=%llu by boot policy\n",srb->Cdb[0],p.lba);
        srb->ScsiStatus=SCSISTAT_CHECK_CONDITION;srb->SrbStatus=SRB_STATUS_ERROR;
        if (srb->SenseInfoBuffer && srb->SenseInfoBufferLength>=18) {
            PUCHAR sense=srb->SenseInfoBuffer;RtlZeroMemory(sense,18);
            sense[0]=0x70;sense[2]=p.key;sense[7]=10;sense[12]=p.asc;sense[13]=p.ascq;
            srb->SrbStatus|=SRB_STATUS_AUTOSENSE_VALID;
        }
        srb->DataTransferLength=0;
    } else if (p.length && !srb->DataBuffer) {
        /* MapBuffers=3 may still return NULL under memory pressure. */
        srb->SrbStatus=SRB_STATUS_ERROR;srb->DataTransferLength=0;
    } else if (p.kind==BKY_SCSI_READ || p.kind==BKY_SCSI_WRITE || p.kind==BKY_SCSI_FLUSH) {
        /* The physical device exposes only UTR slot0. Freeze the Storport
           LUN queue until this one SRB has completed; the extension flag is
           still TRUE because Storport owns that configuration contract. */
        if (!StorPortDeviceBusy(a,srb->PathId,srb->TargetId,srb->Lun,1)) {
            srb->SrbStatus=SRB_STATUS_ERROR;srb->DataTransferLength=0;
            StorPortNotification(RequestComplete,ext,srb);return TRUE;
        }
        a->Active=srb;a->Operation=p.kind;
        a->Deadline=KeQueryInterruptTime()+300000000;
        srb->SrbStatus=SRB_STATUS_PENDING;
        int result=bky_ufs_request_begin(&a->Request,&a->Probe,&p,a->Policy,srb->DataBuffer);
        if(result<0){
            a->Ready=FALSE;a->Active=NULL;
            TRACE("IO begin failed=%d operation=%u faulted=%u; adapter closed\n",result,p.kind,a->Probe.faulted);
            srb->SrbStatus=SRB_STATUS_ERROR;srb->DataTransferLength=0;
            StorPortNotification(RequestComplete,ext,srb);StorPortDeviceReady(a,0,0,0);return TRUE;
        }
        /* A fully cached GPT request completes here without any MMIO command. */
        BkyUfsService(a);return TRUE;
    } else {
        if (p.length) StorPortMoveMemory(srb->DataBuffer,p.reply,p.length);
        srb->SrbStatus=SRB_STATUS_SUCCESS;srb->DataTransferLength=p.length;
    }
    StorPortNotification(RequestComplete,ext,srb);
    return TRUE;
}
static VOID BkyUfsService(BKY_UFS_ADAPTER *a) {
    PSCSI_REQUEST_BLOCK srb=a->Active;
    int result=0;
    if (!srb) return;
    /* Only this SRB's one-shot callback owns its state. No timer is scheduled
       after completion; the LUN stays frozen until RequestComplete. A brief
       bounded check catches fast commands without a system-timer round trip. */
    for(unsigned i=0;a->Request.pending && i<5;i++){
        result=bky_ufs_request_poll(&a->Request,&a->Probe);
        if(result!=1)break;
        if(i<4)StorPortStallExecution(5);
    }
    if(result==1 && KeQueryInterruptTime()<a->Deadline){
        if(a->CompletionTimer){
            BOOLEAN previous=FALSE;
            /* DueTime uses 100ns, relative and negative; 100us, one shot. */
            ULONG status=StorPortRequestHighResolutionTimer(a,a->CompletionTimer,-1000,0,NULL,&previous);
            if(status==STOR_STATUS_SUCCESS)return;
            if(++a->TimerFallbacks<=4)TRACE("high-resolution schedule failed=%x; legacy completion fallback\n",status);
        }
        KeMemoryBarrier();StorPortNotification(RequestTimerCall,a,BkyUfsTimer,1000);return;
    }
    if(result==1){bky_ufs_read_timeout(&a->Probe);result=-6;}
    if (result) {
        a->Ready=FALSE;srb->SrbStatus=SRB_STATUS_ERROR;srb->DataTransferLength=0;
        TRACE("IO completion failed=%d operation=%u OCS=%u restored=%u; adapter closed, DMA pinned\n",
              result,a->Operation,a->Probe.ocs,a->Probe.restored);
    } else {
        srb->SrbStatus=SRB_STATUS_SUCCESS;srb->ScsiStatus=SCSISTAT_GOOD;
        srb->DataTransferLength=a->Request.length;
        a->CachedReads+=a->Request.cached_blocks;a->Flushes+=a->Request.flushes;
        if(a->Operation==BKY_SCSI_READ){
            a->Reads++;a->ReadBytes+=a->Request.length;
            if (a->Reads<=16 || !(a->Reads%1024)) TRACE("read complete count=%u bytes=%llu last=%u cached-blocks=%u OCS=0 private-list=%u\n",
                a->Reads,a->ReadBytes,a->Request.length,a->CachedReads,a->Probe.owned);
        } else if(a->Operation==BKY_SCSI_WRITE){
            a->Writes++;a->WriteBytes+=a->Request.length;
            if(a->Writes<=16 || !(a->Writes%1024))TRACE("normal write complete count=%u bytes=%llu last=%u fua=%u flushes=%u OCS=0 private-list=%u\n",
                a->Writes,a->WriteBytes,a->Request.length,a->Request.fua,a->Flushes,a->Probe.owned);
        } else {if(a->Flushes<=16)TRACE("normal flush complete count=%u OCS=0 private-list=%u\n",a->Flushes,a->Probe.owned);}
    }
    a->Active=NULL;
    StorPortNotification(RequestComplete,a,srb);
    /* Only 0:0:0 is exposed. Storport owns Srb after RequestComplete. */
    StorPortDeviceReady(a,0,0,0);
}
_Use_decl_annotations_
VOID BkyUfsTimer(PVOID ext){
    BKY_UFS_ADAPTER *a=ext;a->TimerCompletions++;BkyUfsService(a);
}
_Use_decl_annotations_
VOID BkyUfsHighResolutionTimer(PVOID timer,PVOID context){
    BKY_UFS_ADAPTER *a=context;
    if(!a || timer!=a->CompletionTimer)return;
    /* Unlike HwTimer, an EX timer callback is not an implicit half-duplex
       miniport callback. Serialize it with StartIo and StopAdapter using the
       port-owned interrupt lock, including callbacks queued before stop. */
    StorPortSynchronizeAccess(a,BkyUfsSynchronizedTimer,NULL);
}
_Use_decl_annotations_
BOOLEAN BkyUfsSynchronizedTimer(PVOID ext,PVOID context){
    BKY_UFS_ADAPTER *a=ext;
    UNREFERENCED_PARAMETER(context);
    if(a->Stopping)return TRUE;
    InterlockedIncrement(&a->TimerCallbacks);KeMemoryBarrier();
    a->TimerCompletions++;BkyUfsService(a);
    InterlockedDecrement(&a->TimerCallbacks);
    return TRUE;
}
_Use_decl_annotations_
BOOLEAN BkyUfsInterrupt(PVOID ext) { UNREFERENCED_PARAMETER(ext);return FALSE; }
_Use_decl_annotations_
BOOLEAN BkyUfsResetBus(PVOID ext,ULONG path) {
    UNREFERENCED_PARAMETER(ext);UNREFERENCED_PARAMETER(path);
    TRACE("ResetBus refused; no controller reset\n");return FALSE;
}
_Use_decl_annotations_
SCSI_ADAPTER_CONTROL_STATUS BkyUfsControl(PVOID ext,SCSI_ADAPTER_CONTROL_TYPE type,PVOID parameters) {
    BKY_UFS_ADAPTER *a=ext;
        if (type==ScsiQuerySupportedControlTypes) {
        PSCSI_SUPPORTED_CONTROL_TYPE_LIST l=parameters;
        if (l->MaxControlType>ScsiStopAdapter) l->SupportedTypeList[ScsiStopAdapter]=TRUE;
        return ScsiAdapterControlSuccess;
    }
    if (type==ScsiStopAdapter) {
        BOOLEAN active;
        /* Storport calls ScsiStopAdapter at DIRQL with InterruptLock held.
           Acquiring StartIoLock/InterruptLock here recursively deadlocks the
           half-duplex port during Windows Setup's first automatic reboot.
           There is no wait or timer cancellation at this elevated IRQL;
           queued callbacks enter the synchronized timer and observe Stopping.
           Keep the timer object, extension and DMA allocations pinned. */
        a->Stopping=TRUE;a->Ready=FALSE;active=a->Active!=NULL || a->TimerCallbacks!=0;
        int released=active?-1:bky_ufs_release(&a->Probe);
        TRACE("StopAdapter v162 port-lock-held=1 irql=%u active=%u release=%d; DMA remains pinned\n",KeGetCurrentIrql(),active,released);
        return active || released?ScsiAdapterControlUnsuccessful:ScsiAdapterControlSuccess;
    }
    return ScsiAdapterControlUnsuccessful;
}
_Use_decl_annotations_
NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING registry) {
    HW_INITIALIZATION_DATA h={0};
    TRACE("DriverEntry version=162 probe=%u disk=%u scratch-mode=%u partition-policy=%u\n",
          BKY_UFS_ENABLE_READ_PROBE,BKY_UFS_ENABLE_READONLY_DISK,BKY_UFS_SCRATCH_MODE,BKY_UFS_PARTITION_POLICY);
    h.HwInitializationDataSize=sizeof(h);
    h.AdapterInterfaceType=Internal;
    h.HwFindAdapter=BkyUfsFind;h.HwInitialize=BkyUfsInitialize;
    h.HwStartIo=BkyUfsStartIo;h.HwInterrupt=BkyUfsInterrupt;
    h.HwResetBus=BkyUfsResetBus;h.HwAdapterControl=BkyUfsControl;
    h.DeviceExtensionSize=sizeof(BKY_UFS_ADAPTER);
    h.NumberOfAccessRanges=1;
    h.MapBuffers=STOR_MAP_ALL_BUFFERS_INCLUDING_READ_WRITE;
    h.NeedPhysicalAddresses=TRUE;
    h.TaggedQueuing=TRUE;
    h.MultipleRequestPerLu=TRUE;
    h.AutoRequestSense=TRUE;
    h.FeatureSupport=STOR_FEATURE_ADAPTER_NOT_REQUIRE_IO_PORT|STOR_FEATURE_SET_ADAPTER_INTERFACE_TYPE;
    h.SrbTypeFlags=SRB_TYPE_FLAG_SCSI_REQUEST_BLOCK;
    h.AddressTypeFlags=STOR_ADDRESS_TYPE_BTL8;
    return (NTSTATUS)StorPortInitialize(driver,registry,&h,NULL);
}
