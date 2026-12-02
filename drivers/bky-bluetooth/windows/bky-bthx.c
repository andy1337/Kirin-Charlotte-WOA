// SPDX-License-Identifier: MIT
// BKY Hi1105 PIO BTHX bus. Requires UEFI-verified, retained firmware.
// No power cycling, firmware loading, DMA, SCO/ISO or idle/wake capabilities.
#include <ntddk.h>
#include <wdf.h>
#include <bthxddi.h>
#include "../bfgx-codec.h"
#include "../uart-v500-pio.h"
#define SLOTS 16u
#define PACKET_BYTES 1500u
#define LOG(...) DbgPrintEx(DPFLTR_IHVDRIVER_ID,DPFLTR_ERROR_LEVEL,"BKYBTHX: " __VA_ARGS__)
typedef struct { ULONG Size; UCHAR Bytes[PACKET_BYTES]; } BKY_BT_PACKET;
typedef struct { BKY_BT_PACKET Packets[SLOTS]; ULONG Head,Count; } BKY_BT_RING;
typedef struct {
    WDFDEVICE Device;
    WDFTIMER Timer;
    WDFSPINLOCK RxLock;
    WDFQUEUE EventQueue,AclQueue;
    volatile LONG Running,Fault;
    PUCHAR Registers;
    struct bky_uart_io Uart;
    struct bky_bfgx_parser Parser;
    BKY_BT_RING Events,Acl;
    ULONG RxFrames,TxFrames,Errors;
} BKY_BT_CONTEXT;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(BKY_BT_CONTEXT,GetContext)
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD AddDevice;
EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
EVT_WDF_DEVICE_D0_ENTRY D0Entry;
EVT_WDF_DEVICE_D0_EXIT D0Exit;
EVT_WDF_TIMER Poll;
EVT_WDF_IO_QUEUE_IO_INTERNAL_DEVICE_CONTROL Ioctl;
EVT_WDF_IO_QUEUE_IO_INTERNAL_DEVICE_CONTROL ChildIoctl;

static unsigned RegRead(void *context,unsigned off) {
    BKY_BT_CONTEXT *c=context; return READ_REGISTER_ULONG((PULONG)(c->Registers+off));
}
static void RegWrite(void *context,unsigned off,unsigned value) {
    BKY_BT_CONTEXT *c=context; WRITE_REGISTER_ULONG((PULONG)(c->Registers+off),value);
}
static void CompletePacket(WDFREQUEST request,const BKY_BT_PACKET *packet,UCHAR type) {
    PVOID out;size_t bytes=0;
    NTSTATUS s=WdfRequestRetrieveOutputBuffer(request,5u+packet->Size,&out,&bytes);
    if(NT_SUCCESS(s)) {
        PBTHX_HCI_READ_WRITE_CONTEXT p=out;
        p->DataLen=packet->Size;p->Type=type;
        RtlCopyMemory(p->Data,packet->Bytes,packet->Size);
    }
    WdfRequestCompleteWithInformation(request,s,NT_SUCCESS(s)?5u+packet->Size:0);
}
static void Pump(BKY_BT_CONTEXT *c,BKY_BT_RING *ring,WDFQUEUE queue,UCHAR type) {
    // Queue ownership handles cancellation while requests wait. Never complete
    // under the spinlock: upper drivers can synchronously submit another read.
    for(ULONG i=0;i<SLOTS;i++) {
        WDFREQUEST request=NULL;BKY_BT_PACKET packet;BOOLEAN fault;
        WdfSpinLockAcquire(c->RxLock);
        fault=c->Fault!=0;
        if(!ring->Count && !fault) {WdfSpinLockRelease(c->RxLock);return;}
        NTSTATUS s=WdfIoQueueRetrieveNextRequest(queue,&request);
        if(!NT_SUCCESS(s)) {WdfSpinLockRelease(c->RxLock);return;}
        if(!fault) {
            packet=ring->Packets[ring->Head];
            ring->Head=(ring->Head+1)%SLOTS;ring->Count--;
        }
        WdfSpinLockRelease(c->RxLock);
        if(fault)WdfRequestComplete(request,STATUS_IO_DEVICE_ERROR);
        else CompletePacket(request,&packet,type);
    }
}
static void Receive(void *context,unsigned char channel,const unsigned char *data,unsigned length) {
    BKY_BT_CONTEXT *c=context;
    if(channel!=1 || !bky_bt_h4_valid(data,length,1))return;
    BKY_BT_RING *ring=data[0]==4?&c->Events:&c->Acl;
    if(length<2 || length-1>PACKET_BYTES) {InterlockedExchange(&c->Fault,1);return;}
    WdfSpinLockAcquire(c->RxLock);
    if(ring->Count==SLOTS) {c->Errors++;InterlockedExchange(&c->Fault,1);}
    else {
        BKY_BT_PACKET *p=&ring->Packets[(ring->Head+ring->Count)%SLOTS];
        p->Size=length-1;RtlCopyMemory(p->Bytes,data+1,p->Size);ring->Count++;
        c->RxFrames++;
        if(c->RxFrames<=16)LOG("RX type=%u bytes=%u frames=%lu\n",data[0],length-1,c->RxFrames);
    }
    WdfSpinLockRelease(c->RxLock);
}
VOID Poll(WDFTIMER timer) {
    BKY_BT_CONTEXT *c=GetContext(WdfTimerGetParentObject(timer));
    UCHAR bytes[256];unsigned done=0;
    if(!c->Running || !c->Registers)return;
    if(!c->Fault) {
        // Hardware RTS bounds incoming traffic when the FIFO fills. Pump up to
        // 1 KiB per tick; process complete BFGX frames without blocking.
        for(ULONG i=0;i<4;i++) {
            int result=bky_uart_receive(&c->Uart,bytes,sizeof(bytes),sizeof(bytes),&done);
            if(result) {
                LOG("RX fault=%d stat=%08x raw=%08x\n",result,RegRead(c,0x14),RegRead(c,0x20));
                InterlockedExchange(&c->Fault,1);break;
            }
            if(done)bky_bfgx_feed(&c->Parser,bytes,done,Receive,c);
            if(done<sizeof(bytes))break;
        }
    }
    Pump(c,&c->Events,c->EventQueue,4);
    Pump(c,&c->Acl,c->AclQueue,2);
}
static NTSTATUS Transmit(BKY_BT_CONTEXT *c,const UCHAR *bytes,ULONG length) {
    ULONG offset=0;unsigned done=0;
    LARGE_INTEGER interval;interval.QuadPart=-10000; // passive, one ms
    for(ULONG attempt=0;attempt<100 && offset<length;attempt++) {
        if(!c->Running || c->Fault)return STATUS_DEVICE_NOT_READY;
        int s=bky_uart_transmit(&c->Uart,bytes+offset,length-offset,1024,&done);
        offset+=done;
        if(s)return STATUS_IO_DEVICE_ERROR;
        if(offset<length)KeDelayExecutionThread(KernelMode,FALSE,&interval);
    }
    if(offset!=length) {InterlockedExchange(&c->Fault,1);return STATUS_IO_TIMEOUT;}
    return STATUS_SUCCESS;
}
VOID Ioctl(WDFQUEUE queue,WDFREQUEST request,size_t outLength,size_t inLength,ULONG code) {
    BKY_BT_CONTEXT *c=GetContext(WdfIoQueueGetDevice(queue));
    PVOID in=NULL,out=NULL;size_t bytes;NTSTATUS s=STATUS_INVALID_DEVICE_REQUEST;ULONG_PTR returned=0;
    UNREFERENCED_PARAMETER(outLength);UNREFERENCED_PARAMETER(inLength);
    if(WdfRequestGetRequestorMode(request)!=KernelMode) {WdfRequestComplete(request,STATUS_ACCESS_DENIED);return;}
    if(code==IOCTL_BTHX_GET_VERSION) {
        s=WdfRequestRetrieveOutputBuffer(request,sizeof(BTHX_VERSION),&out,&bytes);
        if(NT_SUCCESS(s)) {((PBTHX_VERSION)out)->Version=BTHX_DDI_VERSION_1;returned=sizeof(BTHX_VERSION);}
    } else if(code==IOCTL_BTHX_SET_VERSION) {
        s=WdfRequestRetrieveInputBuffer(request,sizeof(BTHX_VERSION),&in,&bytes);
        if(NT_SUCCESS(s) && ((PBTHX_VERSION)in)->Version!=BTHX_DDI_VERSION_1)s=STATUS_REVISION_MISMATCH;
    } else if(code==IOCTL_BTHX_QUERY_CAPABILITIES) {
        s=WdfRequestRetrieveOutputBuffer(request,sizeof(BTHX_CAPABILITIES),&out,&bytes);
        if(NT_SUCCESS(s)) {
            PBTHX_CAPABILITIES p=out;RtlZeroMemory(p,sizeof(*p));
            p->MaxAclTransferInSize=1494;
            // BTHX v1 requires the HCI-bypass route and one channel. No SCO
            // packets cross this UART transport; no Windows audio endpoint is
            // supplied by this driver, so this does not enable SCO audio.
            p->ScoSupport=ScoSupportHCIBypass;p->MaxScoChannels=1;
            returned=sizeof(*p);LOG("capabilities version=1 ACL=1494 SCO=bypass(max1), no audio endpoint, idle=0 wake=0\n");
        }
    } else if(!c->Running || c->Fault) s=STATUS_DEVICE_NOT_READY;
    else if(code==IOCTL_BTHX_READ_HCI) {
        s=WdfRequestRetrieveInputBuffer(request,sizeof(BTHX_HCI_PACKET_TYPE),&in,&bytes);
        if(NT_SUCCESS(s)) {
            ULONG type=*(ULONG *)in;
            if(type!=2 && type!=4)s=STATUS_INVALID_PARAMETER;
            else {
                s=WdfRequestRetrieveOutputBuffer(request,sizeof(BTHX_HCI_READ_WRITE_CONTEXT),&out,&bytes);
                if(NT_SUCCESS(s)) {
                    WDFQUEUE target=type==4?c->EventQueue:c->AclQueue;
                    WdfSpinLockAcquire(c->RxLock);
                    s=WdfRequestForwardToIoQueue(request,target);
                    WdfSpinLockRelease(c->RxLock);
                    // Only the timer drains reads, preserving FIFO completion
                    // order across reentrant submissions and other CPUs.
                    if(NT_SUCCESS(s))return;
                }
            }
        }
    } else if(code==IOCTL_BTHX_WRITE_HCI) {
        s=WdfRequestRetrieveInputBuffer(request,sizeof(BTHX_HCI_READ_WRITE_CONTEXT),&in,&bytes);
        if(NT_SUCCESS(s)) {
            PBTHX_HCI_READ_WRITE_CONTEXT p=in;UCHAR frame[3006];unsigned written=0;
            if(p->DataLen>bytes-5 || bky_bt_encode(p->Type,p->Data,p->DataLen,frame,sizeof(frame),&written))s=STATUS_INVALID_PARAMETER;
            else {
                s=WdfRequestRetrieveOutputBuffer(request,sizeof(ULONG),&out,&bytes);
                if(NT_SUCCESS(s))s=Transmit(c,frame,written);
                if(NT_SUCCESS(s)) {
                    *(ULONG *)out=p->DataLen;returned=sizeof(ULONG);c->TxFrames++;
                    if(c->TxFrames<=32)LOG("TX type=%u bytes=%lu opcode=%04x count=%lu\n",p->Type,p->DataLen,p->Type==1?(p->Data[0]|((ULONG)p->Data[1]<<8)):0,c->TxFrames);
                }
            }
        }
    }
    if(!NT_SUCCESS(s))LOG("IOCTL=%08lx status=%08lx\n",code,(ULONG)s);
    WdfRequestCompleteWithInformation(request,s,returned);
}
VOID ChildIoctl(WDFQUEUE queue,WDFREQUEST request,size_t out,size_t in,ULONG code) {
    WDF_REQUEST_FORWARD_OPTIONS options;
    UNREFERENCED_PARAMETER(out);UNREFERENCED_PARAMETER(in);UNREFERENCED_PARAMETER(code);
    WDF_REQUEST_FORWARD_OPTIONS_INIT(&options);options.Flags=WDF_REQUEST_FORWARD_OPTION_SEND_AND_FORGET;
    WDFDEVICE parent=WdfPdoGetParent(WdfIoQueueGetDevice(queue));
    NTSTATUS s=WdfRequestForwardToParentDeviceIoQueue(request,WdfDeviceGetDefaultQueue(parent),&options);
    if(!NT_SUCCESS(s))WdfRequestComplete(request,s);
}
static NTSTATUS CreateChild(WDFDEVICE parent) {
    PWDFDEVICE_INIT init=WdfPdoInitAllocate(parent);WDFDEVICE child;
    UNICODE_STRING id=RTL_CONSTANT_STRING(L"BKYBTHX\\HI1105");
    UNICODE_STRING compatible=RTL_CONSTANT_STRING(L"MS_BTHX_BTHMINI");
    UNICODE_STRING instance=RTL_CONSTANT_STRING(L"0");
    if(!init)return STATUS_INSUFFICIENT_RESOURCES;
    WdfDeviceInitSetDeviceType(init,FILE_DEVICE_BLUETOOTH);
    NTSTATUS s=WdfPdoInitAssignDeviceID(init,&id);
    if(NT_SUCCESS(s))s=WdfPdoInitAddHardwareID(init,&id);
    if(NT_SUCCESS(s))s=WdfPdoInitAddCompatibleID(init,&compatible);
    if(NT_SUCCESS(s))s=WdfPdoInitAssignInstanceID(init,&instance);
    if(!NT_SUCCESS(s)) {WdfDeviceInitFree(init);return s;}
    WdfPdoInitAllowForwardingRequestToParent(init);
    s=WdfDeviceCreate(&init,WDF_NO_OBJECT_ATTRIBUTES,&child);
    if(!NT_SUCCESS(s)) {if(init)WdfDeviceInitFree(init);return s;}
    WDF_DEVICE_PNP_CAPABILITIES caps;WDF_DEVICE_PNP_CAPABILITIES_INIT(&caps);
    caps.Removable=WdfFalse;caps.UniqueID=WdfTrue;caps.SurpriseRemovalOK=WdfFalse;
    caps.Address=0;caps.UINumber=0;WdfDeviceSetPnpCapabilities(child,&caps);
    WDF_IO_QUEUE_CONFIG config;WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&config,WdfIoQueueDispatchParallel);
    // BthMini queries the transport during AddDevice, before the child enters
    // D0. A power-managed PDO queue would hold that synchronous request and
    // deadlock startup. Hardware-dependent IOCTLs still check parent Running.
    config.PowerManaged=WdfFalse;
    config.EvtIoInternalDeviceControl=ChildIoctl;config.EvtIoDeviceControl=ChildIoctl;
    s=WdfIoQueueCreate(child,&config,WDF_NO_OBJECT_ATTRIBUTES,WDF_NO_HANDLE);
    if(NT_SUCCESS(s))s=WdfFdoAddStaticChild(parent,child);
    if(!NT_SUCCESS(s))WdfObjectDelete(child);
    return s;
}
NTSTATUS Prepare(WDFDEVICE device,WDFCMRESLIST raw,WDFCMRESLIST translated) {
    BKY_BT_CONTEXT *c=GetContext(device);UNREFERENCED_PARAMETER(raw);
    for(ULONG i=0;i<WdfCmResourceListGetCount(translated);i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r=WdfCmResourceListGetDescriptor(translated,i);
        if(r && r->Type==CmResourceTypeMemory && r->u.Memory.Start.QuadPart==0xFF881000 && r->u.Memory.Length==0x1000)
            c->Registers=MmMapIoSpace(r->u.Memory.Start,0x1000,MmNonCached);
    }
    if(!c->Registers)return STATUS_DEVICE_CONFIGURATION_ERROR;
    c->Uart=(struct bky_uart_io){c,RegRead,RegWrite};
    ULONG cfg=RegRead(c,0x28),baud=RegRead(c,0);
    LOG("prepare UART4 cfg=%08lx baud=%08lx stat=%08x raw=%08x\n",cfg,baud,RegRead(c,0x14),RegRead(c,0x20));
    if((cfg&0xffff)!=0x41f || baud!=0x140001) {
        MmUnmapIoSpace(c->Registers,0x1000);c->Registers=NULL;return STATUS_DEVICE_NOT_READY;
    }
    return STATUS_SUCCESS;
}
NTSTATUS Release(WDFDEVICE device,WDFCMRESLIST translated) {
    BKY_BT_CONTEXT *c=GetContext(device);UNREFERENCED_PARAMETER(translated);
    InterlockedExchange(&c->Running,0);WdfTimerStop(c->Timer,TRUE);
    if(c->Registers) {MmUnmapIoSpace(c->Registers,0x1000);c->Registers=NULL;}
    return STATUS_SUCCESS;
}
NTSTATUS D0Entry(WDFDEVICE device,WDF_POWER_DEVICE_STATE previous) {
    BKY_BT_CONTEXT *c=GetContext(device);UNREFERENCED_PARAMETER(previous);
    if(!c->Registers || (RegRead(c,0x28)&0xffff)!=0x41f)return STATUS_DEVICE_NOT_READY;
    bky_bfgx_init(&c->Parser);c->Events.Head=c->Events.Count=c->Acl.Head=c->Acl.Count=0;
    InterlockedExchange(&c->Fault,0);WdfIoQueueStart(c->EventQueue);WdfIoQueueStart(c->AclQueue);
    InterlockedExchange(&c->Running,1);WdfTimerStart(c->Timer,WDF_REL_TIMEOUT_IN_MS(1));
    LOG("D0 8Mbps PIO high-resolution RX, BTHX child ready\n");return STATUS_SUCCESS;
}
NTSTATUS D0Exit(WDFDEVICE device,WDF_POWER_DEVICE_STATE target) {
    BKY_BT_CONTEXT *c=GetContext(device);UNREFERENCED_PARAMETER(target);
    InterlockedExchange(&c->Running,0);WdfTimerStop(c->Timer,TRUE);
    WdfIoQueuePurgeSynchronously(c->EventQueue);WdfIoQueuePurgeSynchronously(c->AclQueue);
    return STATUS_SUCCESS;
}
NTSTATUS AddDevice(WDFDRIVER driver,PWDFDEVICE_INIT init) {
    WDFDEVICE device;WDF_OBJECT_ATTRIBUTES attributes;WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_IO_QUEUE_CONFIG queue;WDF_TIMER_CONFIG timer;NTSTATUS s;
    UNREFERENCED_PARAMETER(driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);pnp.EvtDevicePrepareHardware=Prepare;pnp.EvtDeviceReleaseHardware=Release;
    pnp.EvtDeviceD0Entry=D0Entry;pnp.EvtDeviceD0Exit=D0Exit;WdfDeviceInitSetPnpPowerEventCallbacks(init,&pnp);
    WdfDeviceInitSetDeviceType(init,FILE_DEVICE_BUS_EXTENDER);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes,BKY_BT_CONTEXT);
    s=WdfDeviceCreate(&init,&attributes,&device);if(!NT_SUCCESS(s))return s;
    BKY_BT_CONTEXT *c=GetContext(device);c->Device=device;
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);attributes.ParentObject=device;
    s=WdfSpinLockCreate(&attributes,&c->RxLock);if(!NT_SUCCESS(s))return s;
    WDF_IO_QUEUE_CONFIG_INIT(&queue,WdfIoQueueDispatchManual);queue.PowerManaged=WdfFalse;
    s=WdfIoQueueCreate(device,&queue,WDF_NO_OBJECT_ATTRIBUTES,&c->EventQueue);if(!NT_SUCCESS(s))return s;
    s=WdfIoQueueCreate(device,&queue,WDF_NO_OBJECT_ATTRIBUTES,&c->AclQueue);if(!NT_SUCCESS(s))return s;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queue,WdfIoQueueDispatchSequential);
    queue.EvtIoInternalDeviceControl=Ioctl;queue.EvtIoDeviceControl=Ioctl;
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);attributes.ExecutionLevel=WdfExecutionLevelPassive;
    s=WdfIoQueueCreate(device,&queue,&attributes,WDF_NO_HANDLE);if(!NT_SUCCESS(s))return s;
    WDF_TIMER_CONFIG_INIT_PERIODIC(&timer,Poll,1);timer.AutomaticSerialization=FALSE;timer.UseHighResolutionTimer=TRUE;
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);attributes.ParentObject=device;
    s=WdfTimerCreate(&timer,&attributes,&c->Timer);if(!NT_SUCCESS(s))return s;
    s=CreateChild(device);LOG("AddDevice child=%08lx\n",(ULONG)s);return s;
}
NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING path) {
    WDF_DRIVER_CONFIG config;WDF_DRIVER_CONFIG_INIT(&config,AddDevice);
    LOG("DriverEntry development PIO BTHX; no DMA/SCO/idle\n");
    return WdfDriverCreate(driver,path,WDF_NO_OBJECT_ATTRIBUTES,&config,WDF_NO_HANDLE);
}
