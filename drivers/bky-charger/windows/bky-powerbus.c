// SPDX-License-Identifier: GPL-2.0-only
/* Initial BKY power/sensor bus observation driver. No controller writes, FIFO
 * reads, I2C transfers, MCU startup, SHMEM ACK, charger programming or IOCTLs.
 * Every mapping must match an assigned ACPI BKY0008 memory resource. */
#include <ntddk.h>
#include <wdf.h>
#define TRACE(...) DbgPrintEx(DPFLTR_IHVDRIVER_ID,DPFLTR_ERROR_LEVEL,"BKYPWR: " __VA_ARGS__)
typedef struct {ULONG Base,Bytes;} BANK;
static const BANK Banks[]={
    {0xff88e000,0x1000}, /* I2C6 V400 */
    {0xffb85000,0x1000}, /* MAIN CRG status only */
    {0xff810000,0x1000}, /* I2C6 mux GPIO76/77 */
    {0xff811000,0x1000}, /* Pad provider at +0x800, GPIO76/77 +0x10/+0x14 */
    {0xfb219000,0x1000}, /* AO IPC APPLE, mailbox0/1 only */
    {0x10600000,0xc0000} /* Two contiguous no-map sensorhub reservations */
};
typedef struct {PUCHAR Map[RTL_NUMBER_OF(Banks)];ULONG Entries;} POWERBUS;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(POWERBUS,Context)
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD Add;
EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
EVT_WDF_DEVICE_D0_ENTRY EnterD0;

static ULONG Read(POWERBUS*c,ULONG bank,ULONG offset)
{
    NT_ASSERT(bank<RTL_NUMBER_OF(Banks) && offset<=Banks[bank].Bytes-4 && !(offset&3));
    return READ_REGISTER_ULONG((PULONG)(c->Map[bank]+offset));
}
static void Unmap(POWERBUS*c)
{
    for(ULONG i=0;i<RTL_NUMBER_OF(Banks);i++)if(c->Map[i]) {
        MmUnmapIoSpace(c->Map[i],Banks[i].Bytes);c->Map[i]=NULL;
    }
}
NTSTATUS Prepare(WDFDEVICE d,WDFCMRESLIST raw,WDFCMRESLIST translated)
{
    POWERBUS*c=Context(d);ULONG found=0;
    UNREFERENCED_PARAMETER(raw);
    if(WdfCmResourceListGetCount(translated)!=RTL_NUMBER_OF(Banks))return STATUS_DEVICE_CONFIGURATION_ERROR;
    for(ULONG i=0;i<WdfCmResourceListGetCount(translated);i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r=WdfCmResourceListGetDescriptor(translated,i);
        ULONG j;
        if(!r || r->Type!=CmResourceTypeMemory)goto bad;
        for(j=0;j<RTL_NUMBER_OF(Banks);j++)
            if(r->u.Memory.Start.QuadPart==Banks[j].Base && r->u.Memory.Length==Banks[j].Bytes)break;
        if(j==RTL_NUMBER_OF(Banks) || (found&(1U<<j)))goto bad;
        c->Map[j]=MmMapIoSpaceEx(r->u.Memory.Start,r->u.Memory.Length,PAGE_READONLY|PAGE_NOCACHE);
        if(!c->Map[j]) {Unmap(c);return STATUS_INSUFFICIENT_RESOURCES;}
        found|=1U<<j;
    }
    TRACE("prepare exact six assigned banks mapped read-only; no control interface\n");
    return STATUS_SUCCESS;
bad:
    Unmap(c);return STATUS_DEVICE_CONFIGURATION_ERROR;
}
NTSTATUS Release(WDFDEVICE d,WDFCMRESLIST translated)
{
    UNREFERENCED_PARAMETER(translated);Unmap(Context(d));return STATUS_SUCCESS;
}
NTSTATUS EnterD0(WDFDEVICE d,WDF_POWER_DEVICE_STATE previous)
{
    POWERBUS*c=Context(d);ULONG gate,reset;
    UNREFERENCED_PARAMETER(previous);
    gate=Read(c,1,0x18);reset=Read(c,1,0x68);
    TRACE("D0=%lu gate=%08lx reset=%08lx mux76=%08lx mux77=%08lx pad76=%08lx pad77=%08lx\n",
        ++c->Entries,gate,reset,Read(c,2,0x10),Read(c,2,0x14),Read(c,3,0x810),Read(c,3,0x814));
    if(gate!=MAXULONG && reset!=MAXULONG && (gate&0x40000000) && !(reset&(1U<<19))) {
        TRACE("I2C6 frame=%08lx target=%08lx fifo=%08lx dma=%08lx mask=%08lx state=%08lx\n",
            Read(c,0,0),Read(c,0,4),Read(c,0,0x2c),Read(c,0,0x34),Read(c,0,0x4c),Read(c,0,0x50));
    } else TRACE("I2C6 controller skipped: clock gated/reset/unavailable\n");
    for(ULONG ch=0;ch<2;ch++) {
        ULONG base=ch*0x40;
        TRACE("AO ch=%lu src=%08lx dst=%08lx mode=%08lx mask=%08lx\n",ch,
            Read(c,4,base),Read(c,4,base+0xc),Read(c,4,base+0x10),Read(c,4,base+0x14));
    }
    TRACE("AO lock=%08lx\n",Read(c,4,0xa00));
    /* Actual DT ddr_buff tuples; copied headers only, no ownership release.
     * Values are observations and may be stale across a recovery reboot. */
    const ULONG offsets[]={0x7c00,0x23e00,0xbf000};
    for(ULONG i=0;i<RTL_NUMBER_OF(offsets);i++) {
        ULONG o=offsets[i];
        TRACE("RAM header=%08lx words=%08lx,%08lx,%08lx,%08lx,%08lx\n",Banks[5].Base+o,
            Read(c,5,o),Read(c,5,o+4),Read(c,5,o+8),Read(c,5,o+12),Read(c,5,o+16));
    }
    TRACE("snapshot complete; no I2C transaction, MCU boot or charger control\n");
    return STATUS_SUCCESS;
}
NTSTATUS Add(WDFDRIVER driver,PWDFDEVICE_INIT init)
{
    WDFDEVICE d;WDF_OBJECT_ATTRIBUTES attr;WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    UNREFERENCED_PARAMETER(driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);pnp.EvtDevicePrepareHardware=Prepare;
    pnp.EvtDeviceReleaseHardware=Release;pnp.EvtDeviceD0Entry=EnterD0;
    WdfDeviceInitSetPnpPowerEventCallbacks(init,&pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr,POWERBUS);attr.ExecutionLevel=WdfExecutionLevelPassive;
    return WdfDeviceCreate(&init,&attr,&d);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT object,PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG config;WDF_DRIVER_CONFIG_INIT(&config,Add);
    TRACE("0.0.1.0 read-only HI6526/IOMCU bus observation driver\n");
    return WdfDriverCreate(object,path,WDF_NO_OBJECT_ATTRIBUTES,&config,WDF_NO_HANDLE);
}
