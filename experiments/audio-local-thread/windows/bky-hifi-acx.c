/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * BKY HiFi platform owner / ACX anchor.
 *
 * This first Windows driver stage claims no hardware until ACPI describes
 * the exact shared HiFi window, HiIPCV230 register window and one interrupt.
 * It intentionally does not create render/capture circuits yet: publishing
 * them before the shared mailbox IRQ and packet completion path exist would
 * expose endpoints which cannot safely stream.
 */
#include <ntddk.h>
#include <wdf.h>
#include <acx.h>
#include "bky-hifipcv230.h"
#include "bky-audio-local-test.h"

#define BKY_HIFI_MMIO_BASE       BKY_HIIPCV230_BASE
#define BKY_HIFI_MMIO_LENGTH     BKY_HIIPCV230_BYTES
#define BKY_HIFI_DDR_BASE        0x2F080000ull
#define BKY_HIFI_DDR_LENGTH      0x00580000u

typedef struct _BKY_DEVICE_CONTEXT {
    BOOLEAN ResourcesValidated;
    BOOLEAN InD0;
    ULONG InterruptCount;
    ULONG MmioCount;
    ULONG SharedMemoryCount;
} BKY_DEVICE_CONTEXT, *PBKY_DEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(BKY_DEVICE_CONTEXT, BkyGetDeviceContext)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD BkyEvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE BkyEvtPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE BkyEvtReleaseHardware;
EVT_WDF_DEVICE_D0_ENTRY BkyEvtD0Entry;
EVT_WDF_DEVICE_D0_EXIT BkyEvtD0Exit;

static BOOLEAN
BkyIsExpectedMemory(
    _In_ PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor,
    _In_ ULONGLONG Base,
    _In_ ULONG Length
    )
{
    return Descriptor->Type == CmResourceTypeMemory &&
        (ULONGLONG)Descriptor->u.Memory.Start.QuadPart == Base &&
        Descriptor->u.Memory.Length == Length;
}

static NTSTATUS
BkyValidateTranslatedResources(
    _In_ WDFCMRESLIST Resources,
    _Out_ PBKY_DEVICE_CONTEXT Context
    )
{
    ULONG index;

    Context->MmioCount = 0;
    Context->SharedMemoryCount = 0;
    Context->InterruptCount = 0;

    for (index = 0; index < WdfCmResourceListGetCount(Resources); ++index) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR descriptor =
            WdfCmResourceListGetDescriptor(Resources, index);
        if (descriptor == NULL) {
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        }

        if (BkyIsExpectedMemory(descriptor, BKY_HIFI_MMIO_BASE,
                                BKY_HIFI_MMIO_LENGTH)) {
            ++Context->MmioCount;
        } else if (BkyIsExpectedMemory(descriptor, BKY_HIFI_DDR_BASE,
                                       BKY_HIFI_DDR_LENGTH)) {
            ++Context->SharedMemoryCount;
        } else if (descriptor->Type == CmResourceTypeInterrupt) {
            ++Context->InterruptCount;
        }
    }

    /*
     * The device-tree values are not enough to touch these resources on
     * Windows. Require the ACPI resource translation to match exactly and
     * refuse duplicate aliases. Clock/reset ownership and the mailbox ISR
     * are a separate gate before any register or RAM access is enabled.
     */
    if (Context->MmioCount != 1 || Context->SharedMemoryCount != 1 ||
        Context->InterruptCount != 1) {
        DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                   "BKYHIFI: resource mismatch mmio=%lu ddr=%lu irq=%lu\n",
                   Context->MmioCount, Context->SharedMemoryCount,
                   Context->InterruptCount);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
               "BKYHIFI: ACPI resources matched; DSP and audio endpoints inactive\n");

    return STATUS_SUCCESS;
}

NTSTATUS
BkyEvtPrepareHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
    )
{
    NTSTATUS status;
    PBKY_DEVICE_CONTEXT context = BkyGetDeviceContext(Device);

    UNREFERENCED_PARAMETER(ResourcesRaw);
    context->ResourcesValidated = FALSE;
    context->InD0 = FALSE;

    status = BkyValidateTranslatedResources(ResourcesTranslated, context);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* No MMIO mapping, shared-memory mapping, interrupt connection, DSP
     * command or amplifier operation is performed by this resource gate. */
    context->ResourcesValidated = TRUE;
    return STATUS_SUCCESS;
}

NTSTATUS
BkyEvtReleaseHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesTranslated
    )
{
    PBKY_DEVICE_CONTEXT context = BkyGetDeviceContext(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    context->InD0 = FALSE;
    context->ResourcesValidated = FALSE;
    context->MmioCount = 0;
    context->SharedMemoryCount = 0;
    context->InterruptCount = 0;
    return STATUS_SUCCESS;
}

NTSTATUS
BkyEvtD0Entry(
    _In_ WDFDEVICE Device,
    _In_ WDF_POWER_DEVICE_STATE PreviousState
    )
{
    PBKY_DEVICE_CONTEXT context = BkyGetDeviceContext(Device);
    UNREFERENCED_PARAMETER(PreviousState);

    if (!context->ResourcesValidated) {
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    context->InD0 = TRUE;
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
               "BKYHIFI: D0 diagnostic anchor; no PCM path armed\n");
    return STATUS_SUCCESS;
}

NTSTATUS
BkyEvtD0Exit(
    _In_ WDFDEVICE Device,
    _In_ WDF_POWER_DEVICE_STATE TargetState
    )
{
    PBKY_DEVICE_CONTEXT context = BkyGetDeviceContext(Device);
    UNREFERENCED_PARAMETER(TargetState);

    context->InD0 = FALSE;
    return STATUS_SUCCESS;
}

NTSTATUS
BkyEvtDeviceAdd(
    _In_ WDFDRIVER Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit
    )
{
    NTSTATUS status;
    WDFDEVICE device;
    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_PNPPOWER_EVENT_CALLBACKS powerCallbacks;
    ACX_DEVICEINIT_CONFIG acxInit;
    ACX_DEVICE_CONFIG acxDeviceConfig;

    UNREFERENCED_PARAMETER(Driver);

    ACX_DEVICEINIT_CONFIG_INIT(&acxInit);
    status = AcxDeviceInitInitialize(DeviceInit, &acxInit);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&powerCallbacks);
    powerCallbacks.EvtDevicePrepareHardware = BkyEvtPrepareHardware;
    powerCallbacks.EvtDeviceReleaseHardware = BkyEvtReleaseHardware;
    powerCallbacks.EvtDeviceD0Entry = BkyEvtD0Entry;
    powerCallbacks.EvtDeviceD0Exit = BkyEvtD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &powerCallbacks);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, BKY_DEVICE_CONTEXT);
    status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    RtlZeroMemory(BkyGetDeviceContext(device), sizeof(BKY_DEVICE_CONTEXT));
    ACX_DEVICE_CONFIG_INIT(&acxDeviceConfig);
    return AcxDeviceInitialize(device, &acxDeviceConfig);
}

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
    )
{
    NTSTATUS status;
    WDFDRIVER driver;
    WDF_DRIVER_CONFIG wdfConfig;
    ACX_DRIVER_CONFIG acxConfig;

    WDF_DRIVER_CONFIG_INIT(&wdfConfig, BkyEvtDeviceAdd);
    status = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES,
                             &wdfConfig, &driver);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    ACX_DRIVER_CONFIG_INIT(&acxConfig);
    status = AcxDriverInitialize(driver, &acxConfig);
    if (!NT_SUCCESS(status)) return status;
    /* OS-only v0.0.3.0 test: no TEE provider is bound or called.
     * RunLocalTest does not return until every created thread is joined. */
    struct bky_audio_local_test_result localTest = BkyAudioRunLocalTest();
    NTSTATUS reportStatus = BkyAudioRecordLocalTest(driver, &localTest);
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
        "BKYHIFI: local-test-v3 status=%08lx mask=%lu record=%08lx; secure-calls=0 endpoints=0\n",
        (ULONG)localTest.Status,localTest.PassedMask,(ULONG)reportStatus);
    if (!NT_SUCCESS(reportStatus)) return reportStatus;
    return localTest.Status;
}
