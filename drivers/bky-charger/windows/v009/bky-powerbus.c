// SPDX-License-Identifier: GPL-2.0-only
/* Fixed BKY platform bus with a bounded ordinary-5V charge test.
 * v008: corrected ADC addresses, DT 1000uohm sense, BatteryClass NTC guard,
 * normal-charge setpoints + readback + watchdog + 180s supervised window.
 * Inherits working BUCK; no PD/direct-charge/MCU/DSP/PA or general IOCTLs.
 * Requires revised ACPI: four RW banks, two RO banks, I2C6 GSI391. */
#include <ntddk.h>
#include <wdf.h>
#include <poclass.h>
#include "../bky-battery/bky-battery-private.h"
#include "../bky-battery/battery-snapshot-validate.h"
#include "hi6526-charge-completion.h"
#include "charge-session.h"
#include "i2c6-platform.h"
#include "i2c-v400-config.h"
#include "hi6526-telemetry.h"
#include "hi6526-adc-session.h"
#include "iomcu-config.h"
#include "hifi-pcm.h"
#include "smartpa-sequence.h"
#define TRACE(...) DbgPrintEx(DPFLTR_IHVDRIVER_ID,DPFLTR_ERROR_LEVEL,"BKYPWR: " __VA_ARGS__)
typedef struct {ULONG Base,Bytes;BOOLEAN Writable;} BANK;
static const BANK Banks[]={
    {0xff88e000,0x1000,TRUE},{0xffb85000,0x1000,TRUE},
    {0xff810000,0x1000,TRUE},{0xff811000,0x1000,TRUE},
    {0xfb219000,0x1000,FALSE},{0x10600000,0xc0000,FALSE}
};
typedef struct {
    PUCHAR Map[RTL_NUMBER_OF(Banks)];
    WDFINTERRUPT Interrupt;WDFWAITLOCK BusLock;KEVENT Complete;
    struct bky_i2c_transfer Transfer;
    struct bky_i2c6_platform_state Platform;
    volatile LONG Online;
    volatile LONG IsrCalls,OwnedIsrs,DpcCalls;
    NTSTATUS LastWait;
    ULONG Entries;
    UCHAR Config[4096];
    WDFTIMER PollTimer;
    struct bky_hi6526_identity Identity;
    struct bky_hi6526_state ChargerState;
    ULONG IdentityResult,TelemetryResult,Samples,Failures,Valid;
    ULONGLONG LastAttempt100ns,LastSuccess100ns;
    LONG Stopping;
    struct bky_hi6526_adc_session AdcSession;
    struct bky_hi6526_adc_sample AdcSamples[5];
    struct bky_hi6526_adc_diagnostic AdcDiagnostic[5];
    ULONG AdcResults[5],AdcAttempts,AdcValidMask;
    int32_t AdcChipCelsius;
    uint32_t AdcBatteryMa;
    WDFDEVICE Device;
    WDFIOTARGET BatteryTarget;
    ULONG BatteryTag;
    NTSTATUS BatteryResult;
    struct bky_charge_reading ChargeReading;
    struct bky_charge_session ChargeSession;
    struct bky_charge_completion_config CompletionConfig;
    struct bky_charge_completion_state CompletionState;
    struct bky_battery_private_snapshot BatterySnapshot;
    ULONGLONG LastFullCheck100ns;
    ULONG FullCheckPolls;
    ULONG ChargePolls;

} POWERBUS;
/* Debugger observation only: no IOCTL or arbitrary register interface. Clear
 * before mappings are released. Kept in the link map for exact-build tools. */
POWERBUS * volatile BkyPowerBusContext;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(POWERBUS,Context)
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD Add;
EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
EVT_WDF_DEVICE_D0_ENTRY_POST_INTERRUPTS_ENABLED EnterD0;
EVT_WDF_DEVICE_D0_EXIT_PRE_INTERRUPTS_DISABLED ExitD0;
EVT_WDF_INTERRUPT_ISR Isr;
EVT_WDF_INTERRUPT_DPC Dpc;
EVT_WDF_TIMER Poll;
static uint32_t Read(void *ctx,unsigned bank,unsigned offset)
{
    POWERBUS*c=ctx;
    NT_ASSERT(bank<RTL_NUMBER_OF(Banks) && c->Map[bank] && offset<=Banks[bank].Bytes-4 && !(offset&3));
    return READ_REGISTER_ULONG((PULONG)(c->Map[bank]+offset));
}
static void Write(void *ctx,unsigned bank,unsigned offset,uint32_t value)
{
    POWERBUS*c=ctx;
    NT_ASSERT(bank<4 && c->Map[bank] && offset<=Banks[bank].Bytes-4 && !(offset&3));
    WRITE_REGISTER_ULONG((PULONG)(c->Map[bank]+offset),value);
}
static void DelayUs(void *ctx,unsigned us) {UNREFERENCED_PARAMETER(ctx);KeStallExecutionProcessor(us);}
static uint32_t I2cRead(void *ctx,uint32_t offset) {return Read(ctx,0,offset);}
static void I2cWrite(void *ctx,uint32_t offset,uint32_t value) {Write(ctx,0,offset,value);}
static struct bky_i2c6_platform_io PlatformIo(POWERBUS*c)
{struct bky_i2c6_platform_io io={c,Read,Write,DelayUs};return io;}
static void Unmap(POWERBUS*c)
{
    if(BkyPowerBusContext==c)BkyPowerBusContext=NULL;
    for(ULONG i=0;i<RTL_NUMBER_OF(Banks);i++)if(c->Map[i]) {
        MmUnmapIoSpace(c->Map[i],Banks[i].Bytes);c->Map[i]=NULL;
    }
}
NTSTATUS Prepare(WDFDEVICE d,WDFCMRESLIST raw,WDFCMRESLIST translated)
{
    POWERBUS*c=Context(d);ULONG found=0,interrupts=0;
    if(WdfCmResourceListGetCount(translated)!=RTL_NUMBER_OF(Banks)+1 ||
       WdfCmResourceListGetCount(raw)!=RTL_NUMBER_OF(Banks)+1)return STATUS_DEVICE_CONFIGURATION_ERROR;
    for(ULONG i=0;i<WdfCmResourceListGetCount(translated);i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r=WdfCmResourceListGetDescriptor(translated,i);ULONG j;
        if(!r)goto bad;
        if(r->Type==CmResourceTypeInterrupt) {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR original=WdfCmResourceListGetDescriptor(raw,i);
            if(++interrupts!=1 || (r->Flags&CM_RESOURCE_INTERRUPT_MESSAGE) ||
               (r->Flags&CM_RESOURCE_INTERRUPT_LATCHED) || !original ||
               original->Type!=CmResourceTypeInterrupt || original->u.Interrupt.Vector!=391)goto bad;
            continue;
        }
        if(r->Type!=CmResourceTypeMemory)goto bad;
        for(j=0;j<RTL_NUMBER_OF(Banks);j++)
            if(r->u.Memory.Start.QuadPart==Banks[j].Base && r->u.Memory.Length==Banks[j].Bytes)break;
        if(j==RTL_NUMBER_OF(Banks) || (found&(1U<<j)))goto bad;
        if(!!(r->Flags&CM_RESOURCE_MEMORY_READ_ONLY)==Banks[j].Writable)goto bad;
        c->Map[j]=MmMapIoSpaceEx(r->u.Memory.Start,r->u.Memory.Length,
            (Banks[j].Writable?PAGE_READWRITE:PAGE_READONLY)|PAGE_NOCACHE);
        if(!c->Map[j]) {Unmap(c);return STATUS_INSUFFICIENT_RESOURCES;}
        found|=1U<<j;
    }
    if(found!=0x3f || interrupts!=1)goto bad;
    BkyPowerBusContext=c;
    TRACE("prepare six exact assigned banks RW4/RO2 plus I2C6 interrupt; no user interface\n");
    return STATUS_SUCCESS;
bad:
    Unmap(c);return STATUS_DEVICE_CONFIGURATION_ERROR;
}
NTSTATUS Release(WDFDEVICE d,WDFCMRESLIST translated)
{
    UNREFERENCED_PARAMETER(translated);Unmap(Context(d));return STATUS_SUCCESS;
}
BOOLEAN Isr(WDFINTERRUPT interrupt,ULONG message)
{
    POWERBUS*c=Context(WdfInterruptGetDevice(interrupt));
    UNREFERENCED_PARAMETER(message);
    InterlockedIncrement(&c->IsrCalls);
    if(!c->Online || c->Transfer.result!=BKY_I2C_PENDING)return FALSE;
    ULONG status=Read(c,0,0x44);
    if(!(status&15) && status!=MAXULONG)return FALSE;
    InterlockedIncrement(&c->OwnedIsrs);
    enum bky_i2c_result result=bky_i2c_transfer_irq(&c->Transfer);
    if(result!=BKY_I2C_PENDING)WdfInterruptQueueDpcForIsr(interrupt);
    return TRUE;
}
VOID Dpc(WDFINTERRUPT interrupt,WDFOBJECT associated)
{
    UNREFERENCED_PARAMETER(associated);
    POWERBUS*c=Context(WdfInterruptGetDevice(interrupt));
    InterlockedIncrement(&c->DpcCalls);
    KeSetEvent(&c->Complete,IO_NO_INCREMENT,FALSE);
}
static void Snapshot(POWERBUS*c,const char *stage)
{
    /* Read documented observation/config registers only; never RXDATA. */
    TRACE("snapshot %s frame=%08x addr=%08x hold=%08x fifoctrl=%08x fifo=%08x dma=%08x masked=%08x mask=%08x state=%08x error=%08x\n",
        stage,Read(c,0,0),Read(c,0,4),Read(c,0,0x30),Read(c,0,0x28),Read(c,0,0x2c),
        Read(c,0,0x34),Read(c,0,0x44),Read(c,0,0x4c),Read(c,0,0x50),Read(c,0,0x54));
    TRACE("snapshot %s IRQ calls=%ld owned=%ld DPC=%ld phase=%u received=%u wait=%08x reset=%08x gate=%08x\n",
        stage,c->IsrCalls,c->OwnedIsrs,c->DpcCalls,c->Transfer.phase,c->Transfer.received,
        c->LastWait,Read(c,1,0x68),Read(c,1,0x18));
}
static int BusAcquire(void *ctx)
{
    POWERBUS*c=ctx;
    if(!NT_SUCCESS(WdfWaitLockAcquire(c->BusLock,NULL)))return 0;
    if(!c->Online || c->Stopping) {WdfWaitLockRelease(c->BusLock);return 0;}
    return 1;
}
static void BusRelease(void *ctx) {WdfWaitLockRelease(((POWERBUS*)ctx)->BusLock);}
static int BusTransaction(void *ctx,uint16_t reg,uint8_t *data,size_t bytes,int adc,int write)
{
    POWERBUS*c=ctx;enum bky_i2c_result result;LARGE_INTEGER deadline;
    KeClearEvent(&c->Complete);
    WdfInterruptAcquireLock(c->Interrupt);
    result=adc==2?bky_i2c_transfer_charge_start(&c->Transfer,reg,write,write?*data:0):
        adc==1?bky_i2c_transfer_adc_start(&c->Transfer,reg,write,write?*data:0):
        bky_i2c_transfer_start(&c->Transfer,reg,bytes);
    WdfInterruptReleaseLock(c->Interrupt);
    if(result==BKY_I2C_PENDING) {
        deadline.QuadPart=-100*10000LL; /* native default 100ms, bounded */
        NTSTATUS wait=KeWaitForSingleObject(&c->Complete,Executive,KernelMode,FALSE,&deadline);
        c->LastWait=wait;
        /* Logging at PASSIVE, before taking the DIRQL interrupt lock.
         * This observation can race a late ISR; final result is read locked. */
        if(wait==STATUS_TIMEOUT)Snapshot(c,"timeout-before-lock");
        WdfInterruptAcquireLock(c->Interrupt);
        if(wait==STATUS_TIMEOUT) {
            result=bky_i2c_transfer_timeout(&c->Transfer);
        }
        else result=c->Transfer.result;
        WdfInterruptReleaseLock(c->Interrupt);
    }
    if(result!=BKY_I2C_DONE) {
        TRACE("I2C reg=%04x bytes=%Iu ADC=%d write=%d result=%u source=%08x state=%08x fifo=%08x\n",
            reg,bytes,adc,write,result,c->Transfer.error_source,Read(c,0,0x50),Read(c,0,0x2c));
        return 0;
    }
    return write?1:bky_i2c_transfer_copy(&c->Transfer,data,bytes);
}
static int BusRead(void *ctx,uint16_t reg,uint8_t *data,size_t bytes)
{return BusTransaction(ctx,reg,data,bytes,0,0);}
static int AdcRead(void *ctx,uint16_t reg,uint8_t *value)
{return BusTransaction(ctx,reg,value,1,1,0);}
static int AdcWrite(void *ctx,uint16_t reg,uint8_t value)
{return BusTransaction(ctx,reg,&value,0,1,1);}
static uint64_t AdcNow(void *ctx)
{ULONGLONG stamp;UNREFERENCED_PARAMETER(ctx);return KeQueryInterruptTimePrecise(&stamp)/10;}
static void AdcDelay(void *ctx,unsigned us)
{
    UNREFERENCED_PARAMETER(ctx);
    /* Bounded, one-time D0 diagnostics. No stall call exceeds 50us; the
     * portable ADC engine also checks its actual 10ms conversion deadline. */
    while(us) {ULONG part=us>50?50:us;KeStallExecutionProcessor(part);us-=part;}
}
static void ObserveAdc(POWERBUS*c)
{
    static const unsigned channels[]={BKY_ADC_VUSB,BKY_ADC_VBUS,BKY_ADC_VBAT,BKY_ADC_IBAT,BKY_ADC_TSCHIP};
    struct bky_hi6526_adc_io io={c,BusAcquire,BusRelease,AdcRead,AdcWrite,AdcDelay,AdcNow};
    c->AdcValidMask=0;
    for(ULONG i=0;i<RTL_NUMBER_OF(channels);i++) {
        c->AdcAttempts++;
        c->AdcResults[i]=bky_hi6526_adc_single(&c->AdcSession,&io,c->Identity.chip_id,
            c->Identity.revision,channels[i],&c->AdcSamples[i],&c->AdcDiagnostic[i]);
        struct bky_hi6526_adc_diagnostic*d=&c->AdcDiagnostic[i];
        if(c->ChargePolls<=1 || c->AdcResults[i]!=BKY_ADC_OK)TRACE("ADC ch=%u result=%lu primary=%u polls=%u status=%02x changed=%u restored=%u fault=%u\n",
            channels[i],c->AdcResults[i],d->primary,d->polls,d->status,d->changed,d->cleanup_complete,c->AdcSession.faulted);
        if(c->ChargePolls<=1 || c->AdcResults[i]!=BKY_ADC_OK)TRACE("ADC preflight seen=%02x ctrl0=%02x start=%02x ctrl1=%02x channelH=%02x channelL=%02x sc=%02x lvc=%02x\n",
            d->observed_mask,d->controls[0],d->controls[1],d->controls[2],d->controls[3],d->controls[4],d->sc,d->lvc);
        if(c->AdcResults[i]!=BKY_ADC_OK)break; /* no retries or alternate owner reset */
        c->AdcValidMask|=1U<<i;
        struct bky_hi6526_adc_sample*s=&c->AdcSamples[i];
        if(c->ChargePolls<=1)TRACE("ADC ch=%u raw=%02x%02x value=%u elapsed-us=%I64u; actual one-shot sample\n",
            channels[i],s->high,s->low,s->value,s->completed_us-s->started_us);
        if(channels[i]==BKY_ADC_IBAT && bky_hi6526_v510_ibat_ma(s->value,1000,&c->AdcBatteryMa))
            if(c->ChargePolls<=1)TRACE("ADC battery current magnitude=%lu mA; board source sense=1000uohm\n",(ULONG)c->AdcBatteryMa);
        if(channels[i]==BKY_ADC_TSCHIP && bky_hi6526_v510_chip_temperature(s->value,&c->AdcChipCelsius))
            if(c->ChargePolls<=1)TRACE("ADC chip temperature=%ld C; not battery temperature\n",(LONG)c->AdcChipCelsius);
    }
    if(c->Transfer.faulted)c->Valid=0;
}
static void ReadChargerState(POWERBUS*c)
{
    struct bky_hi6526_bus bus={c,BusAcquire,BusRelease,BusRead};
    struct bky_hi6526_state state;
    c->LastAttempt100ns=KeQueryInterruptTime();
    c->TelemetryResult=bky_hi6526_read_state(&bus,&c->Identity,&state);
    if(c->TelemetryResult==BKY_HI6526_OK) {
        c->ChargerState=state;
        c->LastSuccess100ns=KeQueryInterruptTime();
        c->Samples++;
        c->Valid=1;
        if(c->Samples<=3 || !(c->Samples%6))
            TRACE("sample=%lu HI6526 chip=%08x rev=%04x buck=%u enabled=%u done=%u watchdogFault=%u settingMa=%u DPM=%u thermal=%u raw=%02x,%02x,%02x\n",
                c->Samples,c->Identity.chip_id,c->Identity.revision,
                state.buck_ok,state.charge_enabled,state.charge_done,state.watchdog_fault,
                state.configured_charge_ma,state.dpm,state.thermal,
                state.buck_raw,state.charge_raw,state.watchdog_raw);
    } else {
        /* Keep the last successful payload/time for diagnosis, explicitly
         * invalidate it; never present stale readings as current success. */
        c->Failures++;
        c->Valid=0;
        TRACE("telemetry failure=%lu result=%u last-success=%I64u; periodic reads stopped\n",
            c->Failures,c->TelemetryResult,c->LastSuccess100ns);
    }
}

static const GUID BatteryGuid={0x72631e54,0x78a4,0x11d0,{0xbc,0xf7,0,0xaa,0,0xb7,0xb3,0x2a}};
static int BatteryIo(POWERBUS*c,ULONG code,void *input,ULONG inBytes,void *output,ULONG outBytes)
{
    WDF_MEMORY_DESCRIPTOR in,out;WDF_REQUEST_SEND_OPTIONS options;ULONG_PTR returned=0;
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&in,input,inBytes);
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&out,output,outBytes);
    WDF_REQUEST_SEND_OPTIONS_INIT(&options,WDF_REQUEST_SEND_OPTION_TIMEOUT);
    options.Timeout=WDF_REL_TIMEOUT_IN_MS(250);
    c->BatteryResult=WdfIoTargetSendIoctlSynchronously(c->BatteryTarget,NULL,code,
        &in,&out,&options,&returned);
    return NT_SUCCESS(c->BatteryResult) && returned==outBytes;
}
static void CloseBattery(POWERBUS*c)
{
    if(c->BatteryTarget) {
        WdfIoTargetClose(c->BatteryTarget);WdfObjectDelete(c->BatteryTarget);c->BatteryTarget=NULL;
    }
    c->BatteryTag=0;
}
static int OpenBattery(POWERBUS*c)
{
    PWSTR list=NULL;NTSTATUS status=IoGetDeviceInterfaces(&BatteryGuid,NULL,0,&list);
    if(!NT_SUCCESS(status)) {c->BatteryResult=status;return 0;}
    int found=0;
    for(PWSTR name=list;name && *name;) {
        UNICODE_STRING path;WDF_IO_TARGET_OPEN_PARAMS open;WDF_OBJECT_ATTRIBUTES attr;
        ULONG wait=0,tag=0;WCHAR unique[sizeof(L"BKY-W20N-PUBLIC-TEST-ONLY")/sizeof(WCHAR)]={0};
        RtlInitUnicodeString(&path,name);
        WDF_OBJECT_ATTRIBUTES_INIT(&attr);attr.ParentObject=c->Device;
        status=WdfIoTargetCreate(c->Device,&attr,&c->BatteryTarget);
        if(!NT_SUCCESS(status)) {c->BatteryResult=status;break;}
        WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&open,&path,GENERIC_READ);
        open.ShareAccess=FILE_SHARE_READ|FILE_SHARE_WRITE;
        status=WdfIoTargetOpen(c->BatteryTarget,&open);
        c->BatteryResult=status;
        if(NT_SUCCESS(status) && BatteryIo(c,IOCTL_BATTERY_QUERY_TAG,&wait,sizeof(wait),&tag,sizeof(tag)) && tag) {
            BATTERY_QUERY_INFORMATION query={0};query.BatteryTag=tag;query.InformationLevel=BatteryUniqueID;
            if(BatteryIo(c,IOCTL_BATTERY_QUERY_INFORMATION,&query,sizeof(query),unique,sizeof(unique)) &&
               RtlCompareMemory(unique,L"BKY-W20N-PUBLIC-TEST-ONLY",sizeof(unique))==sizeof(unique)) {
                c->BatteryTag=tag;found=1;break;
            }
        }
        CloseBattery(c);
        name+=path.Length/sizeof(WCHAR)+1;
    }
    if(list)ExFreePool(list);
    if(found)TRACE("matched exact board BatteryClass interface; bounded read-only temperature/status queries\n");
    return found;
}
static int ReadBattery(POWERBUS*c,struct bky_charge_reading*r)
{
    struct bky_battery_private_request request={sizeof(request),BKY_BATTERY_PRIVATE_VERSION,
        BKY_BATTERY_PRIVATE_TAG,0};
    struct bky_battery_private_snapshot sample={0};
    ULONGLONG now;
    RtlZeroMemory(&c->BatterySnapshot,sizeof(c->BatterySnapshot));
    if(!c->BatteryTarget && !OpenBattery(c))return 0;
    if(!BatteryIo(c,BKY_BATTERY_IOCTL_SNAPSHOT,&request,sizeof(request),&sample,sizeof(sample)))return 0;
    now=KeQueryInterruptTime();
    if(bky_battery_snapshot_validate(&sample,now)!=BKY_BATTERY_SNAPSHOT_OK)return 0;
    c->BatterySnapshot=sample;
    r->temperature_decic=sample.temperature_deci_c;
    r->gauge_mv=sample.voltage_mv;
    /* The bounded 180s guard uses the instantaneous gauge sign. The native
     * source-cadence average is retained for the full-charge supervisor. */
    r->rate_ua=-sample.native_current_ua;
    r->capacity_uah=sample.remaining_uah;
    r->completed_us=sample.sample_time_100ns/10;
    r->valid=1;
    return 1;
}
static int ChargeRead(void *ctx,uint16_t reg,uint8_t *value)
{return BusTransaction(ctx,reg,value,1,2,0);}
static int ChargeWrite(void *ctx,uint16_t reg,uint8_t value)
{return BusTransaction(ctx,reg,&value,0,2,1);}
static struct bky_charge_io ChargeIo(POWERBUS*c)
{struct bky_charge_io io={c,ChargeRead,ChargeWrite,AdcNow};return io;}
static void MonitorFull(POWERBUS*c)
{
    ULONGLONG now=KeQueryInterruptTime();
    struct bky_charge_session*s=&c->ChargeSession;
    if(!s->active || c->TelemetryResult!=BKY_HI6526_OK || !c->LastSuccess100ns ||
       now<c->LastSuccess100ns || now-c->LastSuccess100ns>100000000ULL ||
       !bky_battery_snapshot_average_fresh(&c->BatterySnapshot,now))return;
    if(c->LastFullCheck100ns && (now<c->LastFullCheck100ns ||
       now-c->LastFullCheck100ns<300000000ULL))return;
    struct bky_charge_full_sample sample={
        .current_now_ma=-c->BatterySnapshot.native_current_ua/1000,
        .current_avg_ma=c->BatterySnapshot.charge_average_ua/1000,
        .iterm_ma=320,
        .currents_valid=1,
        .charge_enabled=c->ChargerState.charge_enabled,
        .battery_present=!!(c->BatterySnapshot.flags&BKY_BATTERY_PRIVATE_BATTERY_PRESENT),
        .warm_triggered=0
    };
    uint8_t full=0;
    enum bky_charge_completion_result result=bky_charge_completion_full_step(
        &c->CompletionState,&c->CompletionConfig,&sample,&full);
    if(result!=BKY_CHARGE_COMPLETION_OK)return;
    c->LastFullCheck100ns=now;c->FullCheckPolls++;
    TRACE("native full-current check=%lu now-ma=%ld avg-ma=%ld iterm-ma=%lu enabled=%u battery=%u full=%u avg-time=%I64u\n",
        c->FullCheckPolls,sample.current_now_ma,sample.current_avg_ma,sample.iterm_ma,
        sample.charge_enabled,sample.battery_present,full,
        c->BatterySnapshot.charge_average_time_100ns);
    if(full) {
        struct bky_charge_io io=ChargeIo(c);
        int stopped=bky_charge_session_stop(s,&io,BKY_CHARGE_COMPLETE);
        TRACE("native full-stop result=%u off-verified=%u watchdog-owned=%u\n",
            stopped,s->off_verified,s->watchdog_owned);
    }
}
static void MonitorCharge(POWERBUS*c)
{
    struct bky_charge_reading reading={0};struct bky_charge_io io=ChargeIo(c);
    ULONGLONG battery_sample_us=0;
    c->ChargePolls++;
    if(c->ChargeSession.latched)return;
    c->AdcValidMask=0;
    int battery=ReadBattery(c,&reading);
    if(battery)battery_sample_us=reading.completed_us;
    if(battery && c->Valid && !c->Transfer.faulted && !c->AdcSession.faulted) {
        ObserveAdc(c);
        if(c->AdcValidMask==31 && c->AdcChipCelsius>=0 && c->AdcChipCelsius<95) {
            reading.vusb_mv=c->AdcSamples[0].value;reading.vbus_mv=c->AdcSamples[1].value;
            reading.battery_mv=c->AdcSamples[2].value;reading.ibat_ma=c->AdcBatteryMa;
            reading.completed_us=AdcNow(c);
            if(battery_sample_us && battery_sample_us<reading.completed_us)
                reading.completed_us=battery_sample_us;
            reading.max_age_us=10000000;reading.valid=1;
        }
    }
    c->ChargeReading=reading;
    /* Entire configuration/guard/enable or stop holds the existing bus lock.
     * ADC uses that same lock separately; there is no recursive acquisition. */
    if(!BusAcquire(c))return;
    bky_charge_session_step(&c->ChargeSession,&io,&reading);
    MonitorFull(c);
    BusRelease(c);
    struct bky_charge_session*s=&c->ChargeSession;
    TRACE("charge-test poll=%lu reason=%u attempted=%u active=%u latched=%u off-verified=%u battery=%d API=%08x ADC=%lx VUSB=%lu VBUS=%lu VBAT=%lu gauge=%lu NTC-dC=%ld rate-uA=%ld cap-uAh=%lu IBAT-ma=%lu avg-uA=%ld avg-valid=%u sample=%I64u\n",
        c->ChargePolls,s->reason,s->attempted,s->active,s->latched,s->off_verified,battery,c->BatteryResult,
        c->AdcValidMask,reading.vusb_mv,reading.vbus_mv,reading.battery_mv,reading.gauge_mv,
        reading.temperature_decic,reading.rate_ua,reading.capacity_uah,reading.ibat_ma,
        c->BatterySnapshot.charge_average_ua,
        !!(c->BatterySnapshot.flags&BKY_BATTERY_PRIVATE_CHARGE_AVERAGE_VALID),
        c->BatterySnapshot.sample_time_100ns);
    TRACE("charge-guard power=%02x cc=%02x faults=%02x,%02x,%02x,%02x,%02x,%02x,%02x,%02x reg=%04x expected=%02x actual=%02x verified=%lu writes=%lu kicks=%lu watchdog-owned=%u\n",
        s->power_status,s->cc_status,s->faults[0],s->faults[1],s->faults[2],s->faults[3],s->faults[4],s->faults[5],s->faults[6],s->faults[7],
        s->last_reg,s->expected,s->actual,s->verified,s->writes,s->kicks,s->watchdog_owned);
}

VOID Poll(WDFTIMER timer)
{
    POWERBUS*c=Context(WdfTimerGetParentObject(timer));
    if(!c->Online || c->IdentityResult!=BKY_HI6526_OK || c->Transfer.faulted)return;
    ReadChargerState(c);
    MonitorCharge(c);
    /* A one-shot timer avoids piling up work. Only a complete valid sample
     * schedules another read; failed transport needs a real D0 re-entry. */
    WdfWaitLockAcquire(c->BusLock,NULL);
    if(c->Online && !c->Stopping && c->Valid && !c->Transfer.faulted)
        WdfTimerStart(c->PollTimer,WDF_REL_TIMEOUT_IN_MS(5000));
    WdfWaitLockRelease(c->BusLock);
}
static void ObserveOtherDomains(POWERBUS*c)
{
    LARGE_INTEGER counter=KeQueryPerformanceCounter(NULL);
    /* Ordinary context RAM only, not IOMCU shared memory. The firmware time
     * correlation and calibration must be established before a real MCU boot. */
    int config=bky_iomcu_config_build(c->Config,sizeof(c->Config),(uint64_t)counter.QuadPart,KeQueryInterruptTime()*100);
    unsigned scenes=0;
    for(unsigned i=0;i<6;i++)scenes+=(unsigned)bky_smartpa_boards[i].scene_count;
    UCHAR open[32];struct bky_hifi_pcm_format format={2,48000,240,4,0};
    int pcm=bky_hifi_pcm_open(open,0,0,0,&format);
    TRACE("shared core ABI: IOMCU16 config=%d PCM=%d stockTFA9874 scenes=%u; no MCU/DSP/PA activation\n",config,pcm,scenes);
    for(unsigned ch=0;ch<2;ch++) {
        unsigned o=ch*0x40;
        TRACE("AO ch=%u src=%08x dst=%08x mode=%08x mask=%08x\n",ch,
            Read(c,4,o),Read(c,4,o+12),Read(c,4,o+16),Read(c,4,o+20));
    }
    const unsigned offsets[]={0x7c00,0x23e00,0xbf000};
    for(unsigned i=0;i<RTL_NUMBER_OF(offsets);i++) {
        unsigned o=offsets[i];
        TRACE("RAM header=%08x words=%08x,%08x,%08x,%08x,%08x\n",Banks[5].Base+o,
            Read(c,5,o),Read(c,5,o+4),Read(c,5,o+8),Read(c,5,o+12),Read(c,5,o+16));
    }
}
NTSTATUS EnterD0(WDFDEVICE d,WDF_POWER_DEVICE_STATE previous)
{
    POWERBUS*c=Context(d);struct bky_i2c6_platform_io platform=PlatformIo(c);
    struct bky_i2c_io io={c,I2cRead,I2cWrite};struct bky_i2c_config config;
    UNREFERENCED_PARAMETER(previous);
    c->Valid=0;c->Samples=0;c->Failures=0;c->Stopping=0;
    c->ChargeReading=(struct bky_charge_reading){0};
        c->ChargeSession=(struct bky_charge_session){0};c->ChargePolls=0;
    bky_charge_completion_board_defaults(&c->CompletionConfig);
    c->CompletionState=(struct bky_charge_completion_state){0};
    c->LastFullCheck100ns=0;c->FullCheckPolls=0;
    c->BatteryResult=STATUS_DEVICE_NOT_READY;

    c->Identity=(struct bky_hi6526_identity){0};
    c->ChargerState=(struct bky_hi6526_state){0};
    c->IdentityResult=BKY_HI6526_IO;c->TelemetryResult=BKY_HI6526_IO;
    c->LastAttempt100ns=0;c->LastSuccess100ns=0;
    c->AdcSession=(struct bky_hi6526_adc_session){0};
    RtlZeroMemory(c->AdcSamples,sizeof(c->AdcSamples));
    RtlZeroMemory(c->AdcDiagnostic,sizeof(c->AdcDiagnostic));
    for(ULONG i=0;i<RTL_NUMBER_OF(c->AdcResults);i++)c->AdcResults[i]=MAXULONG;
    c->AdcAttempts=0;c->AdcValidMask=0;c->AdcChipCelsius=0;c->AdcBatteryMa=0;
    TRACE("D0=%lu CRG gate=%08x reset=%08x mux=%08x div=%08x parent=%08x\n",++c->Entries,
        Read(c,1,0x18),Read(c,1,0x68),Read(c,1,0xac),Read(c,1,0xe8),Read(c,1,0xf8));
    ObserveOtherDomains(c);
    enum bky_i2c6_attach_result attached=bky_i2c6_attach(&platform,&c->Platform);
    TRACE("I2C6 attach=%u rate=%u gateAdded=%u pinsChanged=%x\n",attached,c->Platform.clock_hz,
        c->Platform.gate_added,c->Platform.changed);
    if(attached!=BKY_I2C6_ATTACHED)return STATUS_SUCCESS;
    int reset=bky_i2c6_reset_idle(&platform,&c->Platform);
    TRACE("I2C6 native local reset=%d status=%08x\n",reset,Read(c,1,0x68));
    if(!reset) {bky_i2c6_detach(&platform,&c->Platform);return STATUS_SUCCESS;}
    enum bky_i2c_result configured=BKY_I2C_ARGUMENT;
    if(bky_i2c_config_build(c->Platform.clock_hz,1,0x3e003e,1,&config))
        configured=bky_i2c_config_apply(&io,&config);
    TRACE("I2C6 config=%u state=%08x fifo=%08x dma=%08x mask=%08x\n",configured,
        Read(c,0,0x50),Read(c,0,0x2c),Read(c,0,0x34),Read(c,0,0x4c));
    if(configured!=BKY_I2C_DONE) {bky_i2c6_detach(&platform,&c->Platform);return STATUS_SUCCESS;}
    if(!bky_i2c_transfer_init(&c->Transfer,&io)) {bky_i2c6_detach(&platform,&c->Platform);return STATUS_SUCCESS;}
    InterlockedExchange(&c->Online,1);
    Snapshot(c,"before-identify");
    struct bky_hi6526_bus bus={c,BusAcquire,BusRelease,BusRead};struct bky_hi6526_identity id;
    enum bky_hi6526_result identified=bky_hi6526_identify(&bus,&id);
    if(identified==BKY_HI6526_OK && (id.chip_id!=0x36323536 || id.revision!=0x1005))
        identified=BKY_HI6526_UNKNOWN_REVISION;
    c->IdentityResult=identified;
    if(identified==BKY_HI6526_OK) {
        c->Identity=id;
        ReadChargerState(c);
        /* Defer ADC + charging until passive polling: battery may start later. */
        if(c->Valid && !c->Transfer.faulted)WdfTimerStart(c->PollTimer,WDF_REL_TIMEOUT_IN_MS(5000));
    } else TRACE("HI6526 identify=%u; no fallback model or settings writes\n",identified);
    TRACE("D0 complete; bounded 5V normal-charge test waits for measured NTC/source; no MCU/DSP/PA control\n");
    return STATUS_SUCCESS;
}
NTSTATUS ExitD0(WDFDEVICE d,WDF_POWER_DEVICE_STATE target)
{
    POWERBUS*c=Context(d);struct bky_i2c6_platform_io io=PlatformIo(c);
    UNREFERENCED_PARAMETER(target);
    /* IRQs remain available until a bounded in-flight read completes. Stop
     * its timer synchronously before masking the controller or unmapping.
     * Serialize the no-rearm flag with Poll's rearm decision, then drop the
     * lock before waiting for any timer callback blocked on that same lock. */
    WdfWaitLockAcquire(c->BusLock,NULL);
    c->Stopping=1;
    WdfWaitLockRelease(c->BusLock);
    WdfTimerStop(c->PollTimer,TRUE);
    WdfWaitLockAcquire(c->BusLock,NULL);
    if(c->Online && c->ChargeSession.attempted && !c->ChargeSession.off_verified) {
        struct bky_charge_io charge=ChargeIo(c);
        bky_charge_session_stop(&c->ChargeSession,&charge,BKY_CHARGE_POWER_EXIT);
        TRACE("power-exit charge-off-verified=%u watchdog-owned=%u reason=%u\n",
            c->ChargeSession.off_verified,c->ChargeSession.watchdog_owned,c->ChargeSession.reason);
    }
    CloseBattery(c);
    WdfInterruptAcquireLock(c->Interrupt);
    if(c->Online) {bky_i2c_transfer_timeout(&c->Transfer);Write(c,0,0x4c,0);}
    InterlockedExchange(&c->Online,0);
    c->Valid=0;
    WdfInterruptReleaseLock(c->Interrupt);
    bky_i2c6_detach(&io,&c->Platform);
    WdfWaitLockRelease(c->BusLock);
    return STATUS_SUCCESS;
}
NTSTATUS Add(WDFDRIVER driver,PWDFDEVICE_INIT init)
{
    WDFDEVICE d;WDF_OBJECT_ATTRIBUTES attr;WDF_PNPPOWER_EVENT_CALLBACKS pnp;WDF_INTERRUPT_CONFIG irq;WDF_TIMER_CONFIG timer;NTSTATUS status;
    UNREFERENCED_PARAMETER(driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);pnp.EvtDevicePrepareHardware=Prepare;
    pnp.EvtDeviceReleaseHardware=Release;pnp.EvtDeviceD0EntryPostInterruptsEnabled=EnterD0;
    pnp.EvtDeviceD0ExitPreInterruptsDisabled=ExitD0;WdfDeviceInitSetPnpPowerEventCallbacks(init,&pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr,POWERBUS);attr.ExecutionLevel=WdfExecutionLevelPassive;
    status=WdfDeviceCreate(&init,&attr,&d);if(!NT_SUCCESS(status))return status;
    POWERBUS*c=Context(d);c->Device=d;KeInitializeEvent(&c->Complete,SynchronizationEvent,FALSE);
    WDF_OBJECT_ATTRIBUTES_INIT(&attr);attr.ParentObject=d;
    status=WdfWaitLockCreate(&attr,&c->BusLock);if(!NT_SUCCESS(status))return status;
    WDF_INTERRUPT_CONFIG_INIT(&irq,Isr,Dpc);irq.AutomaticSerialization=FALSE;
    /* No automatic parent serialization: DPC runs at DISPATCH even though the
     * device callbacks run at PASSIVE. Hardware ISR uses its interrupt lock. */
    status=WdfInterruptCreate(d,&irq,WDF_NO_OBJECT_ATTRIBUTES,&c->Interrupt);
    if(!NT_SUCCESS(status))return status;
    WDF_TIMER_CONFIG_INIT(&timer,Poll);timer.AutomaticSerialization=FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&attr);attr.ParentObject=d;attr.ExecutionLevel=WdfExecutionLevelPassive;
    return WdfTimerCreate(&timer,&attr,&c->PollTimer);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT object,PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG config;WDF_DRIVER_CONFIG_INIT(&config,Add);
    TRACE("0.0.9.1 shared-core 5V session; source-cadence 10-sample battery-current average from kernel-only snapshot\n");
    return WdfDriverCreate(object,path,WDF_NO_OBJECT_ATTRIBUTES,&config,WDF_NO_HANDLE);
}
