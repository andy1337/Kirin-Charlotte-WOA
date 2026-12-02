// SPDX-License-Identifier: GPL-2.0-only
/* Board-specific read-only HI6421V900 Windows battery miniclass driver.
 * BatteryClass integration follows the documented KMDF/WDM interfaces.
 * No charger programming, thermal policy changes, user register IOCTLs,
 * counter resets, PMIC writes, or power-transition implementation. */
#include <ntddk.h>
#include <wdf.h>
#include <batclass.h>
#include <wmistr.h>
#include <wmilib.h>
#include "battery-model.h"
#include "battery-runtime.h"
#include "battery-temperature.h"
#include "battery-native-current-average.h"
#include "bky-battery-private.h"
#include "hi6421v900-spmi.h"

#define TRACE(...) DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "BKYBAT: " __VA_ARGS__)
#define POLL_MS 5000
#define TAG 1
typedef struct {
    WDFDEVICE Device;
    WDFWAITLOCK StateLock, ClassLock;
    WDFTIMER Timer;
    WDFWORKITEM Work;
    PUCHAR Registers;
    PVOID ClassHandle;
    WMILIB_CONTEXT Wmi;
    struct bky_spmi_reader Reader;
    struct bky_gauge_snapshot Snapshot;
    struct bky_battery_estimate Estimate;
    struct bky_battery_runtime Runtime;
    struct bky_battery_native_current_average NativeCurrentAverage;
    BATTERY_STATUS Status;
    ULONG FullCapacity, Failures, Samples;
    ULONG TemperatureDeciKelvin;
    ULONGLONG TemperatureTimeMs;
    ULONGLONG SampleTime100ns, TemperatureTime100ns, Sequence;
    USHORT TemperatureAdc;
    enum bky_gauge_read_result TemperatureResult;
    BOOLEAN Valid, EstimateValid, WmiRegistered, TemperatureValid;
    volatile LONG Running, Queued;
} BKY_BATTERY;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(BKY_BATTERY, Context)
static UNICODE_STRING RegistryPath;
/* Exact device NV capture. This package is for BKY-W20N serial
 * PUBLIC-TEST-ONLY only; it is not a generic uncalibrated PMIC driver. */
static const struct bky_gauge_calibration Calibration = {1000000, 0, 971732, 0, 1000};
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD Add;
EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
EVT_WDF_DEVICE_D0_ENTRY EnterD0;
EVT_WDF_DEVICE_D0_EXIT LeaveD0;
EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT ClassInit;
EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP ClassCleanup;
EVT_WDFDEVICE_WDM_IRP_PREPROCESS Control;
EVT_WDFDEVICE_WDM_IRP_PREPROCESS SystemControl;
EVT_WDF_TIMER Timer;
EVT_WDF_WORKITEM Work;
BCLASS_QUERY_TAG_CALLBACK QueryTag;
BCLASS_QUERY_INFORMATION_CALLBACK QueryInformation;
BCLASS_QUERY_STATUS_CALLBACK QueryStatus;
BCLASS_SET_INFORMATION_CALLBACK SetInformation;
BCLASS_SET_STATUS_NOTIFY_CALLBACK SetNotify;
BCLASS_DISABLE_STATUS_NOTIFY_CALLBACK DisableNotify;
WMI_QUERY_REGINFO_CALLBACK QueryWmiRegInfo;
WMI_QUERY_DATABLOCK_CALLBACK QueryWmiData;

static uint32_t Read32(void *context, uint32_t offset)
{
    BKY_BATTERY *c = context;
    NT_ASSERT(offset == 0x920 || offset == 0x924);
    return READ_REGISTER_ULONG((PULONG)(c->Registers + offset));
}
static void Write32(void *context, uint32_t offset, uint32_t value)
{
    BKY_BATTERY *c = context;
    NT_ASSERT(offset == 0x700 && (value & 0xffff0000U) == 0x86090000U);
    WRITE_REGISTER_ULONG((PULONG)(c->Registers + offset), value);
}
static void Delay(void *context, unsigned us)
{
    UNREFERENCED_PARAMETER(context);
    KeStallExecutionProcessor(us);
}
/* The state lock serializes the entire coherent snapshot and cached state.
 * Firmware SPMI calls run pre-OS or after driver D0 exit, not in this worker. */
static int Acquired(void *context) { UNREFERENCED_PARAMETER(context); return 1; }
static void Released(void *context) { UNREFERENCED_PARAMETER(context); }
static int Read8(void *context, uint16_t reg, uint8_t *value)
{
    BKY_BATTERY *c = context;
    return bky_spmi_gauge_read8(&c->Reader, reg, value);
}
static void Sample(BKY_BATTERY *c)
{
    struct bky_gauge_snapshot snapshot;
    struct bky_gauge_electrical electrical;
    struct bky_battery_estimate estimate;
    struct bky_gauge_bus bus = {c, Acquired, Released, Read8};
    enum bky_gauge_read_result r;
    BATTERY_STATUS s = {0};
    r = bky_hi6421v900_snapshot(&bus, &snapshot);
    if (r != BKY_GAUGE_OK ||
        !bky_hi6421v900_decode(snapshot.voltage24, snapshot.current24, &Calibration, &electrical) ||
        electrical.voltage_uv < 2500000 || electrical.voltage_uv > 4700000 ||
        electrical.current_ua < -20000000 || electrical.current_ua > 20000000) {
        if (++c->Failures >= 3) c->Valid = FALSE;
        c->TemperatureValid = FALSE;
        c->TemperatureTime100ns = 0;
        c->SampleTime100ns = 0;
        bky_battery_native_current_average_reset(&c->NativeCurrentAverage);
        bky_battery_runtime_reset(&c->Runtime);
        if (c->Failures <= 3) TRACE("read failure result=%u faulted=%u count=%lu\n", r, c->Reader.faulted, c->Failures);
        return;
    }
    c->Failures = 0;
    /* Same v900 SOH TBAT source as the native coul_get_tbat; never use the
     * saved OCV reference temperature as a live sensor. Independent failure
     * cannot invalidate an otherwise good capacity/status sample. */
    {
        uint16_t adc;
        int32_t deci_c;
        c->TemperatureResult = bky_battery_temperature_read(&bus, &adc, &deci_c);
        c->TemperatureValid = c->TemperatureResult == BKY_GAUGE_OK;
        if (c->TemperatureValid) {
            c->TemperatureAdc = adc;
            c->TemperatureDeciKelvin = (ULONG)(deci_c + 2732);
            c->TemperatureTime100ns = KeQueryInterruptTime();
            c->TemperatureTimeMs = c->TemperatureTime100ns / 10000;
        }
    }
    c->Snapshot = snapshot;
    s.Voltage = (ULONG)electrical.voltage_uv / 1000;
    /* Relative capacities use uAh, so the relative rate is uA/hour capacity.
     * Native positive current is discharge; Windows positive rate is charge. */
    s.Rate = -electrical.current_ua;
    s.Capacity = BATTERY_UNKNOWN_CAPACITY;
    if (snapshot.status0 & 2) s.PowerState |= BATTERY_POWER_ON_LINE;
    if (electrical.current_ua > 20000) s.PowerState |= BATTERY_DISCHARGING;
    else if ((snapshot.status0 & 2) && electrical.current_ua < -20000)
        s.PowerState |= BATTERY_CHARGING;
    if (bky_battery_estimate(&snapshot, &Calibration, 0, 0, &estimate)) {
        c->EstimateValid = TRUE;
        c->Estimate = estimate;
        c->FullCapacity = estimate.full_uah;
        s.Capacity = estimate.remaining_uah;
        if (estimate.permille <= 30 && (s.PowerState & BATTERY_DISCHARGING))
            s.PowerState |= BATTERY_CRITICAL;
        bky_battery_runtime_sample(&c->Runtime, KeQueryInterruptTime() / 10000,
            estimate.net_discharge_uah, electrical.current_ua,
            !!(snapshot.status0 & 2), 1);
        bky_battery_native_current_average_sample(&c->NativeCurrentAverage,
            KeQueryInterruptTime() / 10000,
            snapshot.counters.charge_seconds + snapshot.counters.discharge_seconds,
            estimate.net_discharge_uah, electrical.current_ua);
    } else {
        c->EstimateValid = FALSE;
        c->FullCapacity = 0;
        bky_battery_runtime_reset(&c->Runtime);
        bky_battery_native_current_average_reset(&c->NativeCurrentAverage);
    }
    c->SampleTime100ns = KeQueryInterruptTime();
    c->Sequence++;
    c->Status = s;
    c->Valid = TRUE;
    c->Samples++;
    if (c->Samples < 5 || c->Samples % 12 == 0)
        TRACE("sample=%lu V=%lu I=%ld cap=%lu full=%lu state=%lx refT=%d OCV=%04x ccOut=%I64u ccIn=%I64u NTC=%u Tdk=%lu Tr=%u\n",
            c->Samples, s.Voltage, electrical.current_ua, s.Capacity, c->FullCapacity,
            s.PowerState, snapshot.saved_ocv_temperature, snapshot.saved_ocv16,
            snapshot.counters.out40, snapshot.counters.in40, c->TemperatureAdc,
            c->TemperatureValid ? c->TemperatureDeciKelvin : 0, c->TemperatureResult);
}
static NTSTATUS Copy(PVOID out, ULONG size, PULONG returned, const void *data, ULONG bytes)
{
    *returned = bytes;
    if (size < bytes) return STATUS_BUFFER_TOO_SMALL;
    RtlCopyMemory(out, data, bytes);
    return STATUS_SUCCESS;
}
NTSTATUS QueryTag(PVOID context, PULONG tag)
{
    BKY_BATTERY *c = context;
    WdfWaitLockAcquire(c->StateLock, NULL);
    *tag = c->Valid ? TAG : BATTERY_TAG_INVALID;
    WdfWaitLockRelease(c->StateLock);
    return *tag ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}
NTSTATUS QueryStatus(PVOID context, ULONG tag, PBATTERY_STATUS status)
{
    BKY_BATTERY *c = context;
    NTSTATUS r = STATUS_NO_SUCH_DEVICE;
    WdfWaitLockAcquire(c->StateLock, NULL);
    if (tag == TAG && c->Valid) { *status = c->Status; r = STATUS_SUCCESS; }
    WdfWaitLockRelease(c->StateLock);
    return r;
}
NTSTATUS QueryInformation(PVOID context, ULONG tag, BATTERY_QUERY_INFORMATION_LEVEL level,
    LONG atRate, PVOID buffer, ULONG length, PULONG returned)
{
    BKY_BATTERY *c = context;
    BATTERY_INFORMATION info = {0};
    BATTERY_REPORTING_SCALE scale;
    ULONG seconds;
    NTSTATUS r = STATUS_INVALID_DEVICE_REQUEST;
    *returned = 0;
    WdfWaitLockAcquire(c->StateLock, NULL);
    if (tag != TAG || !c->Valid) { r = STATUS_NO_SUCH_DEVICE; goto done; }
    switch (level) {
    case BatteryInformation:
        info.Capabilities = BATTERY_SYSTEM_BATTERY | BATTERY_CAPACITY_RELATIVE;
        info.Technology = 1;
        RtlCopyMemory(info.Chemistry, "LION", 4);
        info.DesignedCapacity = 10000000;
        info.FullChargedCapacity = c->FullCapacity ? c->FullCapacity : BATTERY_UNKNOWN_CAPACITY;
        info.DefaultAlert1 = c->FullCapacity / 10;
        info.DefaultAlert2 = c->FullCapacity / 20;
        /* No live persistent cycle learning yet: CycleCount=0 means unsupported.
         * Full capacity is the vendor model estimate, not learned pack health. */
        r = Copy(buffer, length, returned, &info, sizeof(info)); break;
    case BatteryGranularityInformation:
        scale.Granularity = 10000; scale.Capacity = 10000000;
        r = Copy(buffer, length, returned, &scale, sizeof(scale)); break;
    case BatteryDeviceName:
        r = Copy(buffer, length, returned, L"BKY-W20N HI6421V900 Battery", sizeof(L"BKY-W20N HI6421V900 Battery")); break;
    case BatteryManufactureName:
        r = Copy(buffer, length, returned, L"Huawei", sizeof(L"Huawei")); break;
    case BatteryUniqueID:
        r = Copy(buffer, length, returned, L"BKY-W20N-PUBLIC-TEST-ONLY", sizeof(L"BKY-W20N-PUBLIC-TEST-ONLY")); break;
    case BatteryEstimatedTime:
        seconds = bky_battery_runtime_seconds(&c->Runtime,
            KeQueryInterruptTime() / 10000, c->Status.Capacity, atRate);
        r = Copy(buffer, length, returned, &seconds, sizeof(seconds)); break;
    case BatteryTemperature:
        if (c->TemperatureValid &&
            KeQueryInterruptTime() / 10000 - c->TemperatureTimeMs <= 20000)
            r = Copy(buffer, length, returned, &c->TemperatureDeciKelvin, sizeof(ULONG));
        break;
    /* No manufacture date, pack serial or charging limits have been acquired. */
    default: break;
    }
done:
    WdfWaitLockRelease(c->StateLock);
    return r;
}
NTSTATUS SetInformation(PVOID context, ULONG tag, BATTERY_SET_INFORMATION_LEVEL level, PVOID buffer)
{
    UNREFERENCED_PARAMETER(context); UNREFERENCED_PARAMETER(tag);
    UNREFERENCED_PARAMETER(level); UNREFERENCED_PARAMETER(buffer);
    return STATUS_NOT_SUPPORTED;
}
NTSTATUS SetNotify(PVOID context, ULONG tag, PBATTERY_NOTIFY notify)
{
    UNREFERENCED_PARAMETER(context); UNREFERENCED_PARAMETER(notify);
    return tag == TAG ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}
NTSTATUS DisableNotify(PVOID context)
{
    UNREFERENCED_PARAMETER(context); return STATUS_SUCCESS;
}
void Timer(WDFTIMER timer)
{
    BKY_BATTERY *c = Context(WdfTimerGetParentObject(timer));
    if (InterlockedCompareExchange(&c->Running, 0, 0) &&
        InterlockedCompareExchange(&c->Queued, 1, 0) == 0) WdfWorkItemEnqueue(c->Work);
}
void Work(WDFWORKITEM work)
{
    BKY_BATTERY *c = Context(WdfWorkItemGetParentObject(work));
    BOOLEAN changed = FALSE, valid;
    BATTERY_STATUS before;
    ULONG full;
    WdfWaitLockAcquire(c->StateLock, NULL);
    if (c->Running && c->Registers) {
        before = c->Status; valid = c->Valid; full = c->FullCapacity;
        Sample(c);
        changed = valid != c->Valid || full != c->FullCapacity ||
            before.Capacity != c->Status.Capacity || before.PowerState != c->Status.PowerState ||
            before.Voltage != c->Status.Voltage || before.Rate != c->Status.Rate;
    }
    WdfWaitLockRelease(c->StateLock);
    if (changed) {
        WdfWaitLockAcquire(c->ClassLock, NULL);
        if (c->ClassHandle) BatteryClassStatusNotify(c->ClassHandle);
        WdfWaitLockRelease(c->ClassLock);
    }
    InterlockedExchange(&c->Queued, 0);
}
NTSTATUS Prepare(WDFDEVICE device, WDFCMRESLIST raw, WDFCMRESLIST translated)
{
    BKY_BATTERY *c = Context(device);
    ULONG found = 0;
    UNREFERENCED_PARAMETER(raw);
    for (ULONG i = 0; i < WdfCmResourceListGetCount(translated); ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = WdfCmResourceListGetDescriptor(translated, i);
        if (d->Type == CmResourceTypeMemory) {
            if (++found != 1 || d->u.Memory.Start.QuadPart != 0xfb210000 || d->u.Memory.Length != 0x1000)
                return STATUS_DEVICE_CONFIGURATION_ERROR;
        } else if (d->Type != CmResourceTypeDevicePrivate) return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    if (found != 1) return STATUS_DEVICE_CONFIGURATION_ERROR;
    {
        PHYSICAL_ADDRESS address; address.QuadPart = 0xfb210000;
        c->Registers = MmMapIoSpaceEx(address, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    }
    if (!c->Registers) return STATUS_INSUFFICIENT_RESOURCES;
    c->Reader.context = c; c->Reader.read32 = Read32;
    c->Reader.write32 = Write32; c->Reader.delay_us = Delay; c->Reader.faulted = 0;
    TRACE("resources SPMI=fb210000 channel=2 SID=9 read-only model=BCYCAE calibration=NV\n");
    return STATUS_SUCCESS;
}
NTSTATUS Release(WDFDEVICE device, WDFCMRESLIST translated)
{
    BKY_BATTERY *c = Context(device);
    UNREFERENCED_PARAMETER(translated);
    if (c->Registers) { MmUnmapIoSpace(c->Registers, 0x1000); c->Registers = NULL; }
    return STATUS_SUCCESS;
}
NTSTATUS EnterD0(WDFDEVICE device, WDF_POWER_DEVICE_STATE previous)
{
    BKY_BATTERY *c = Context(device);
    UNREFERENCED_PARAMETER(previous);
    WdfWaitLockAcquire(c->StateLock, NULL);
    bky_battery_runtime_reset(&c->Runtime);
    bky_battery_native_current_average_reset(&c->NativeCurrentAverage);
    c->SampleTime100ns = 0;
    c->TemperatureTime100ns = 0;
    c->Sequence = 0;
    c->EstimateValid = FALSE;
    c->TemperatureValid = FALSE;
    Sample(c);
    WdfWaitLockRelease(c->StateLock);
    InterlockedExchange(&c->Running, 1);
    WdfTimerStart(c->Timer, WDF_REL_TIMEOUT_IN_MS(POLL_MS));
    return STATUS_SUCCESS;
}
NTSTATUS LeaveD0(WDFDEVICE device, WDF_POWER_DEVICE_STATE next)
{
    BKY_BATTERY *c = Context(device);
    UNREFERENCED_PARAMETER(next);
    InterlockedExchange(&c->Running, 0);
    WdfTimerStop(c->Timer, TRUE);
    WdfWorkItemFlush(c->Work);
    WdfWaitLockAcquire(c->StateLock, NULL);
    c->TemperatureValid = FALSE;
    WdfWaitLockRelease(c->StateLock);
    return STATUS_SUCCESS;
}
NTSTATUS QueryWmiRegInfo(PDEVICE_OBJECT object, PULONG flags, PUNICODE_STRING instance,
    PUNICODE_STRING *path, PUNICODE_STRING mof, PDEVICE_OBJECT *pdo)
{
    WDFDEVICE d = WdfWdmDeviceGetWdfDeviceHandle(object);
    UNREFERENCED_PARAMETER(instance); UNREFERENCED_PARAMETER(mof);
    *flags = WMIREG_FLAG_INSTANCE_PDO; *path = &RegistryPath;
    *pdo = WdfDeviceWdmGetPhysicalDevice(d);
    return STATUS_SUCCESS;
}
NTSTATUS QueryWmiData(PDEVICE_OBJECT object, PIRP irp, ULONG index, ULONG instance,
    ULONG count, PULONG lengths, ULONG available, PUCHAR buffer)
{
    BKY_BATTERY *c = Context(WdfWdmDeviceGetWdfDeviceHandle(object));
    NTSTATUS r;
    UNREFERENCED_PARAMETER(instance); UNREFERENCED_PARAMETER(count);
    if (!lengths) return WmiCompleteRequest(object, irp, STATUS_BUFFER_TOO_SMALL, 0, IO_NO_INCREMENT);
    r = BatteryClassQueryWmiDataBlock(c->ClassHandle, object, irp, index, lengths, available, buffer);
    if (r == STATUS_WMI_GUID_NOT_FOUND) r = WmiCompleteRequest(object, irp, r, 0, IO_NO_INCREMENT);
    return r;
}
NTSTATUS ClassInit(WDFDEVICE device)
{
    BKY_BATTERY *c = Context(device);
    BATTERY_MINIPORT_INFO_V1_1 i = {0};
    NTSTATUS r;
    i.MajorVersion = BATTERY_CLASS_MAJOR_VERSION; i.MinorVersion = BATTERY_CLASS_MINOR_VERSION_1;
    i.Context = c; i.QueryTag = QueryTag; i.QueryInformation = QueryInformation;
    i.QueryStatus = QueryStatus; i.SetInformation = SetInformation;
    i.SetStatusNotify = SetNotify; i.DisableStatusNotify = DisableNotify;
    i.Pdo = WdfDeviceWdmGetPhysicalDevice(device); i.Fdo = WdfDeviceWdmGetDeviceObject(device);
    WdfWaitLockAcquire(c->ClassLock, NULL);
    r = BatteryClassInitializeDevice((PBATTERY_MINIPORT_INFO)&i, &c->ClassHandle);
    WdfWaitLockRelease(c->ClassLock);
    if (!NT_SUCCESS(r)) return r;
    c->Wmi.QueryWmiRegInfo = QueryWmiRegInfo; c->Wmi.QueryWmiDataBlock = QueryWmiData;
    r = IoWMIRegistrationControl(i.Fdo, WMIREG_ACTION_REGISTER);
    c->WmiRegistered = NT_SUCCESS(r);
    TRACE("class registration=%08x WMI=%u\n", r, c->WmiRegistered);
    return r;
}
void ClassCleanup(WDFDEVICE device)
{
    BKY_BATTERY *c = Context(device);
    if (c->WmiRegistered) {
        IoWMIRegistrationControl(WdfDeviceWdmGetDeviceObject(device), WMIREG_ACTION_DEREGISTER);
        c->WmiRegistered = FALSE;
    }
    WdfWaitLockAcquire(c->ClassLock, NULL);
    if (c->ClassHandle) { BatteryClassUnload(c->ClassHandle); c->ClassHandle = NULL; }
    WdfWaitLockRelease(c->ClassLock);
}
NTSTATUS Control(WDFDEVICE device, PIRP irp)
{
    BKY_BATTERY *c = Context(device);
    NTSTATUS r = STATUS_NOT_SUPPORTED;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    if (stack->Parameters.DeviceIoControl.IoControlCode == BKY_BATTERY_IOCTL_SNAPSHOT) {
        struct bky_battery_private_request request;
        struct bky_battery_private_snapshot response;
        ULONGLONG now;
        if (irp->RequestorMode != KernelMode) r = STATUS_ACCESS_DENIED;
        else if (KeGetCurrentIrql() != PASSIVE_LEVEL) r = STATUS_INVALID_DEVICE_STATE;
        else if (stack->Parameters.DeviceIoControl.InputBufferLength != sizeof(request) ||
            stack->Parameters.DeviceIoControl.OutputBufferLength < sizeof(response) ||
            !irp->AssociatedIrp.SystemBuffer) r = STATUS_BUFFER_TOO_SMALL;
        else {
            RtlCopyMemory(&request, irp->AssociatedIrp.SystemBuffer, sizeof(request));
            if (request.size != sizeof(request) || request.version != BKY_BATTERY_PRIVATE_VERSION ||
                request.tag != BKY_BATTERY_PRIVATE_TAG || request.reserved != 0)
                r = STATUS_INVALID_PARAMETER;
            else {
                RtlZeroMemory(&response, sizeof(response));
                now = KeQueryInterruptTime();
                WdfWaitLockAcquire(c->StateLock, NULL);
                if (!c->Running || !c->Valid || !c->EstimateValid || !c->SampleTime100ns ||
                    now < c->SampleTime100ns || now - c->SampleTime100ns > 150000000ULL)
                    r = STATUS_DEVICE_NOT_READY;
                else {
                    response.size = sizeof(response);
                    response.version = BKY_BATTERY_PRIVATE_VERSION;
                    response.tag = BKY_BATTERY_PRIVATE_TAG;
                    response.flags = BKY_BATTERY_PRIVATE_VALID;
                    response.sequence = c->Sequence;
                    response.sample_time_100ns = c->SampleTime100ns;
                    response.counter_out40 = c->Snapshot.counters.out40;
                    response.counter_in40 = c->Snapshot.counters.in40;
                    response.net_discharge_uah = c->Estimate.net_discharge_uah;
                    response.voltage_mv = c->Status.Voltage;
                    response.remaining_uah = c->Estimate.remaining_uah;
                    response.full_uah = c->FullCapacity;
                    response.native_current_ua = c->Estimate.native_current_ua;
                    response.power_state = c->Status.PowerState;
                    if (c->Status.PowerState & BATTERY_POWER_ON_LINE)
                        response.flags |= BKY_BATTERY_PRIVATE_EXTERNAL_POWER;
                    if (c->Status.PowerState & BATTERY_CHARGING)
                        response.flags |= BKY_BATTERY_PRIVATE_CHARGING;
                    if (c->Status.PowerState & BATTERY_DISCHARGING)
                        response.flags |= BKY_BATTERY_PRIVATE_DISCHARGING;
                    if (c->TemperatureValid && c->TemperatureTime100ns &&
                        now >= c->TemperatureTime100ns &&
                        now - c->TemperatureTime100ns <= 200000000ULL) {
                        response.flags |= BKY_BATTERY_PRIVATE_TEMPERATURE_VALID;
                        response.temperature_time_100ns = c->TemperatureTime100ns;
                        response.temperature_deci_c = (LONG)c->TemperatureDeciKelvin - 2732;
                        response.temperature_adc = c->TemperatureAdc;
                        /* Native pmu_coul_core_is_battery_exist uses the live
                         * NTC window (-40C, 80C) as its presence test. */
                        if (response.temperature_deci_c > -400 && response.temperature_deci_c < 800)
                            response.flags |= BKY_BATTERY_PRIVATE_BATTERY_PRESENT;
                    }
                    if (c->NativeCurrentAverage.valid) {
                        response.flags |= BKY_BATTERY_PRIVATE_CHARGE_AVERAGE_VALID;
                        response.charge_average_ua = c->NativeCurrentAverage.average_charge_ma * 1000;
                        response.charge_average_time_100ns = c->NativeCurrentAverage.average_time_ms * 10000ULL;
                    }
                    RtlCopyMemory(irp->AssociatedIrp.SystemBuffer, &response, sizeof(response));
                    irp->IoStatus.Information = sizeof(response);
                    r = STATUS_SUCCESS;
                }
                WdfWaitLockRelease(c->StateLock);
            }
        }
        irp->IoStatus.Status = r;
        if (!NT_SUCCESS(r)) irp->IoStatus.Information = 0;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return r;
    }
    WdfWaitLockAcquire(c->ClassLock, NULL);
    if (c->ClassHandle) r = BatteryClassIoctl(c->ClassHandle, irp);
    WdfWaitLockRelease(c->ClassLock);
    if (r != STATUS_NOT_SUPPORTED) return r;
    /* No power-managed fallback queue: unsupported/late requests complete
     * immediately, so stop/rebalance cannot strand a battery IOCTL. */
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED; irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_NOT_SUPPORTED;
}
NTSTATUS SystemControl(WDFDEVICE device, PIRP irp)
{
    BKY_BATTERY *c = Context(device);
    SYSCTL_IRP_DISPOSITION disposition = IrpForward;
    NTSTATUS r = STATUS_NOT_SUPPORTED;
    WdfWaitLockAcquire(c->ClassLock, NULL);
    if (c->ClassHandle) r = BatteryClassSystemControl(c->ClassHandle, &c->Wmi,
        WdfDeviceWdmGetDeviceObject(device), irp, &disposition);
    WdfWaitLockRelease(c->ClassLock);
    if (disposition == IrpProcessed) return r;
    if (disposition == IrpNotCompleted) { IoCompleteRequest(irp, IO_NO_INCREMENT); return r; }
    IoSkipCurrentIrpStackLocation(irp);
    return WdfDeviceWdmDispatchPreprocessedIrp(device, irp);
}
NTSTATUS Add(WDFDRIVER driver, PWDFDEVICE_INIT init)
{
    WDFDEVICE device;
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES attributes, child;
    WDF_TIMER_CONFIG timer;
    WDF_WORKITEM_CONFIG work;
    BKY_BATTERY *c;
    NTSTATUS r;
    UNREFERENCED_PARAMETER(driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = Prepare; pnp.EvtDeviceReleaseHardware = Release;
    pnp.EvtDeviceD0Entry = EnterD0; pnp.EvtDeviceD0Exit = LeaveD0;
    pnp.EvtDeviceSelfManagedIoInit = ClassInit; pnp.EvtDeviceSelfManagedIoCleanup = ClassCleanup;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
    r = WdfDeviceInitAssignWdmIrpPreprocessCallback(init, Control, IRP_MJ_DEVICE_CONTROL, NULL, 0);
    if (!NT_SUCCESS(r)) return r;
    r = WdfDeviceInitAssignWdmIrpPreprocessCallback(init, SystemControl, IRP_MJ_SYSTEM_CONTROL, NULL, 0);
    if (!NT_SUCCESS(r)) return r;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, BKY_BATTERY);
    r = WdfDeviceCreate(&init, &attributes, &device); if (!NT_SUCCESS(r)) return r;
    c = Context(device); c->Device = device;
    WDF_OBJECT_ATTRIBUTES_INIT(&child); child.ParentObject = device;
    r = WdfWaitLockCreate(&child, &c->StateLock); if (!NT_SUCCESS(r)) return r;
    r = WdfWaitLockCreate(&child, &c->ClassLock); if (!NT_SUCCESS(r)) return r;
    WDF_WORKITEM_CONFIG_INIT(&work, Work); work.AutomaticSerialization = FALSE;
    r = WdfWorkItemCreate(&work, &child, &c->Work); if (!NT_SUCCESS(r)) return r;
    WDF_TIMER_CONFIG_INIT_PERIODIC(&timer, Timer, POLL_MS); timer.AutomaticSerialization = FALSE;
    return WdfTimerCreate(&timer, &child, &c->Timer);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT object, PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG config;
    WDFDRIVER driver;
    NTSTATUS r;
    WDF_DRIVER_CONFIG_INIT(&config, Add);
    r = WdfDriverCreate(object, path, WDF_NO_OBJECT_ATTRIBUTES, &config, &driver);
    if (NT_SUCCESS(r)) {
        RegistryPath.Buffer = WdfDriverGetRegistryPath(driver);
        RegistryPath.Length = path->Length; RegistryPath.MaximumLength = path->Length + sizeof(WCHAR);
    }
    return r;
}
