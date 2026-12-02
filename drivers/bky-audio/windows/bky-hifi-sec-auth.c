/* SPDX-License-Identifier: GPL-2.0-only */
/* Internal Windows boundary, not a user IOCTL or a hardware transport. */
#include <ntddk.h>
#include "../hifi-sec-auth.h"

/* The native TEE context, command page, registered pool, RPC workers and
 * caller identity are not established by the audio ACPI device. Do not start
 * authentication merely because the diagnostic entered D0. Future provider
 * binding must be private to a reviewed platform owner, never caller flags. */
NTSTATUS
BkyHiFiTrustedLoadAvailability(VOID)
{
    return STATUS_NOT_SUPPORTED;
}

/* This compilation unit deliberately has no DriverEntry/PnP/D0 hook and no
 * SMC/FF-A instruction, MMIO mapping, raw physical access or arbitrary IOCTL.
 * Transaction and wire modules are linked and retained for build validation;
 * no installed audio behavior changes until a real provider is implemented. */
