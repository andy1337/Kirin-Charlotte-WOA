// SPDX-License-Identifier: BSD-2-Clause-Patent
// Board facts: captured DT powerhold@FB22A000, sysctrl@0xFB21B000.
// Register semantics: vendor dfx_poweroff.c and gpio_hiv500.c/hiv500_gpio.h.
// GPIO176 is bank5 pin16. Pin17 on the same bank is touch CS: masked writes
// are mandatory. No GPIO reset/IRQ/pinmux or charger programming here.
#include <PiDxe.h>
#include <Guid/EventGroup.h>
#include <Library/BaseLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeLib.h>

#define BKY_POWER_SYSCTRL 0xFB21B000ULL
#define BKY_POWER_GPIO    0xFB22A000ULL
#define BKY_POWER_SPMI    0xFB210000ULL
STATIC VOID *mBkyPowerSysctrl;
STATIC VOID *mBkyPowerGpio;
STATIC VOID *mBkyPowerSpmi;
STATIC EFI_EVENT mBkyPowerVirtualEvent;
STATIC BOOLEAN mBkyPowerReady;
STATIC BOOLEAN mBkyResetReasonReady;

STATIC VOID EFIAPI BkyPowerVirtualAddressChange(EFI_EVENT Event, VOID *Context)
{
  EFI_STATUS SysStatus,GpioStatus;
  VOID *Sys=mBkyPowerSysctrl,*Gpio=mBkyPowerGpio;
  (VOID)Event; (VOID)Context;
  if (!mBkyPowerReady) return;
  SysStatus=EfiConvertPointer(0,&Sys);
  GpioStatus=EfiConvertPointer(0,&Gpio);
  // A failed conversion must never leave physical addresses accessible to
  // a subsequent runtime call. Convert both even if the first one fails.
  mBkyPowerReady=!EFI_ERROR(SysStatus) && !EFI_ERROR(GpioStatus);
  mBkyPowerSysctrl=mBkyPowerReady ? Sys : NULL;
  mBkyPowerGpio=mBkyPowerReady ? Gpio : NULL;
  if (mBkyResetReasonReady) {
    VOID *Spmi=mBkyPowerSpmi;
    mBkyResetReasonReady=!EFI_ERROR(EfiConvertPointer(0,&Spmi));
    mBkyPowerSpmi=mBkyResetReasonReady ? Spmi : NULL;
  }
}

STATIC EFI_STATUS BkyPowerMapRuntimePage(EFI_PHYSICAL_ADDRESS Address)
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR D;
  EFI_STATUS Status;
  Status=gDS->GetMemorySpaceDescriptor(Address,&D);
  if (EFI_ERROR(Status)) return Status;
  // These pages already exist in the board's MMIO map. Do not create a new
  // resource, reinterpret RAM, or widen the aperture on a mismatch.
  if (D.GcdMemoryType!=EfiGcdMemoryTypeMemoryMappedIo ||
      D.BaseAddress>Address || D.Length<EFI_PAGE_SIZE ||
      Address-D.BaseAddress>D.Length-EFI_PAGE_SIZE ||
      (D.Attributes&EFI_MEMORY_UC)==0 ||
      (D.Capabilities&(EFI_MEMORY_UC|EFI_MEMORY_RUNTIME))!=
                       (EFI_MEMORY_UC|EFI_MEMORY_RUNTIME)) return EFI_UNSUPPORTED;
  return gDS->SetMemorySpaceAttributes(Address,EFI_PAGE_SIZE,
                                      D.Attributes|EFI_MEMORY_RUNTIME);
}

STATIC VOID BkyPowerHoldInitialize(VOID)
{
  EFI_STATUS Status;
  mBkyPowerReady=FALSE;
  mBkyResetReasonReady=FALSE;
  mBkyPowerSysctrl=mBkyPowerGpio=mBkyPowerSpmi=NULL;
  // No MMIO reads/writes during construction. Changes here describe memory
  // to the OS; actual powerhold writes occur only in ResetShutdown().
  Status=BkyPowerMapRuntimePage(BKY_POWER_SYSCTRL);
  if (EFI_ERROR(Status)) return;
  Status=BkyPowerMapRuntimePage(BKY_POWER_GPIO);
  if (EFI_ERROR(Status)) return;
  mBkyPowerSysctrl=(VOID *)(UINTN)BKY_POWER_SYSCTRL;
  mBkyPowerGpio=(VOID *)(UINTN)BKY_POWER_GPIO;
  Status=BkyPowerMapRuntimePage(BKY_POWER_SPMI);
  if (!EFI_ERROR(Status)) {
    mBkyPowerSpmi=(VOID *)(UINTN)BKY_POWER_SPMI;
    mBkyResetReasonReady=TRUE;
  }
  Status=gBS->CreateEventEx(EVT_NOTIFY_SIGNAL,TPL_NOTIFY,
                BkyPowerVirtualAddressChange,NULL,
                &gEfiEventVirtualAddressChangeGuid,&mBkyPowerVirtualEvent);
  mBkyPowerReady=!EFI_ERROR(Status);
  if (EFI_ERROR(Status)) { mBkyResetReasonReady=FALSE;mBkyPowerSpmi=NULL; }
}

// Native pmic_set_reboot_reason(COLDBOOT), main PMIC SID9, channel2.
// Only ResetCold/ResetWarm use this. Never fabricate boot-success stages,
// consume recovery requests, clear logs, or touch charger registers.
STATIC BOOLEAN BkyResetPmicByte(UINT32 Register,BOOLEAN Write,UINT32 *Value)
{
  UINTN Base,Attempt;UINT32 Status;
  if (!mBkyResetReasonReady || Register>0xffff || Value==NULL) return FALSE;
  Base=(UINTN)mBkyPowerSpmi;
  if (Write) {
    if (Register!=0x0428 || *Value!=0x10) return FALSE;
    MmioWrite32(Base+0x704,*Value<<24);
  }
  MmioWrite32(Base+0x700,(Write ? 0x85090000U : 0x86090000U)|Register);
  for (Attempt=0;Attempt<10000;Attempt++) {
    Status=MmioRead32(Base+0x920);
    if ((Status&1)!=0) {
      if ((Status&4)!=0) { mBkyResetReasonReady=FALSE;return FALSE; }
      if (!Write) *Value=MmioRead32(Base+0x924)>>24;
      return TRUE;
    }
  }
  // An unfinished controller command must never be overwritten.
  mBkyResetReasonReady=FALSE;
  return FALSE;
}
STATIC VOID BkyPrepareNativeReset(VOID)
{
  UINT32 Version=0,Reason=0;
  if (!BkyResetPmicByte(0,FALSE,&Version) || Version!=0x36 ||
      !BkyResetPmicByte(0x0428,FALSE,&Reason)) return;
  // FF is the observed bootloader-cleared value. Preserve any other explicit
  // request instead of overriding a recovery/maintenance reboot reason.
  if (Reason!=0xff) return;
  Reason=0x10;
  if (!BkyResetPmicByte(0x0428,TRUE,&Reason)) return;
  if (!BkyResetPmicByte(0x0428,FALSE,&Reason) || Reason!=0x10)
    mBkyResetReasonReady=FALSE;
}

STATIC BOOLEAN BkyPowerHoldShutdown(VOID)
{
  UINTN Sys,Gpio;
  UINT32 Protect;
  if (!mBkyPowerReady) return FALSE;
  Sys=(UINTN)mBkyPowerSysctrl; Gpio=(UINTN)mBkyPowerGpio;
  // SYSCTRL +31c: clear protect bit15 with write-enable bit31. Preserve
  // the other fields exactly as the native clear_powerhold_protect().
  Protect=MmioRead32(Sys+0x31c);
  MmioWrite32(Sys+0x31c,(Protect&~BIT15)|BIT31);
  // hiv500_direction_output(pin16,0): high-half bank data has its mask in
  // bit16, data in bit0; pin16 direction uses +08+4*16 and mask20/data4.
  MmioWrite32(Gpio+0x00,BIT16);
  MmioWrite32(Gpio+0x48,BIT20|BIT4);
  // Ordering/readback only; no dependency on boot-only timers or logging.
  (VOID)MmioRead32(Gpio+0x48);
  return TRUE;
}
