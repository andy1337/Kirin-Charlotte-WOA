// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyUsbRegLib.h>
#include <Library/IoLib.h>
#include <Library/DebugLib.h>
#include <Library/TimerLib.h>

STATIC
BOOLEAN
ValidAddress (UINTN Address)
{
  CONST UINTN Bases[] = {
    0xEFB02000, 0xFFB81000, 0xEFA02000, 0xFB21B000,
    0xFB913000, 0xEFAB0000, 0xFFB85000
  };
  UINTN Index;
  // Only combo-PHY offsets used by the captured v2 USB-only setup. Do not
  // expose the entire 32 KiB PHY bank to arbitrary register tuples.
  CONST UINTN ComboOffsets[] = {
    0x10, 0x2C, 0xA14, 0xA80, 0xA88, 0x2314, 0x2714,
    0x2318, 0x2718, 0x2330, 0x2730, 0x2334, 0x2734, 0x2380, 0x2780
  };
  if ((Address & 3) != 0) {
    return FALSE;
  }
  for (Index = 0; Index < sizeof (Bases) / sizeof (Bases[0]); Index++) {
    if (Address >= Bases[Index] && Address - Bases[Index] <= 0xFFC) {
      return TRUE;
    }
  }
  for (Index = 0; Index < sizeof (ComboOffsets) / sizeof (ComboOffsets[0]); Index++) {
    if (Address == 0xEFA40000 + ComboOffsets[Index]) {
      return TRUE;
    }
  }
  return FALSE;
}

EFI_STATUS
BkyUsbRegWrite (CONST BKY_USB_REG *Operations, UINTN Count)
{
  UINTN Index;
  UINT32 Value;
  CONST BKY_USB_REG *Op;
  if (Operations == NULL || Count == 0 || Count > 16) {
    return EFI_INVALID_PARAMETER;
  }
  for (Index = 0; Index < Count; Index++) {
    Op = &Operations[Index];
    if (!ValidAddress (Op->Address) || Op->Kind > BkyRegMasked ||
        (INT32)Op->Kind < 0 ||
        (Op->Kind == BkyRegHiword && ((Op->Mask | Op->Value) & 0xFFFF0000) != 0)) {
      return EFI_INVALID_PARAMETER;
    }
  }
  for (Index = 0; Index < Count; Index++) {
    Op = &Operations[Index];
    DEBUG ((DEBUG_WARN, "BKY REG begin: tick=%Lu index=%u addr=%lx kind=%u value=%08x mask=%08x\n",
      GetPerformanceCounter (), (UINT32)Index, (UINT64)Op->Address,
      (UINT32)Op->Kind, Op->Value, Op->Mask));
    Value = Op->Value;
    if (Op->Kind == BkyRegHiword) {
      Value |= Op->Mask << 16;
    } else if (Op->Kind == BkyRegMasked) {
      Value = (MmioRead32 (Op->Address) & ~Op->Mask) | (Value & Op->Mask);
    }
    MmioWrite32 (Op->Address, Value);
    DEBUG ((DEBUG_WARN, "BKY REG end: tick=%Lu index=%u addr=%lx written=%08x\n",
      GetPerformanceCounter (), (UINT32)Index, (UINT64)Op->Address, Value));
  }
  return EFI_SUCCESS;
}

EFI_STATUS
BkyUsbRegTest (CONST BKY_USB_REG *Operation, BOOLEAN *Matches)
{
  if (Operation == NULL || Matches == NULL ||
      !ValidAddress (Operation->Address) || Operation->Kind != BkyRegCompare) {
    return EFI_INVALID_PARAMETER;
  }
  *Matches = (MmioRead32 (Operation->Address) & Operation->Mask) == Operation->Value;
  return EFI_SUCCESS;
}

EFI_STATUS
BkyUsbRegWait (CONST BKY_USB_REG *Operation, UINTN Attempts,
               UINTN IntervalUs, BKY_USB_DELAY Delay)
{
  UINTN Index;
  EFI_STATUS Status;
  BOOLEAN Matches;
  if (Attempts == 0 || Attempts > 10000 || IntervalUs > 1000 ||
      (IntervalUs != 0 && Delay == NULL)) {
    return EFI_INVALID_PARAMETER;
  }
  DEBUG ((DEBUG_WARN, "BKY WAIT begin: tick=%Lu attempts=%u interval_us=%u\n",
    GetPerformanceCounter (), (UINT32)Attempts, (UINT32)IntervalUs));
  for (Index = 0; Index < Attempts; Index++) {
    Status = BkyUsbRegTest (Operation, &Matches);
    if (EFI_ERROR (Status) || Matches) {
      DEBUG ((DEBUG_WARN, "BKY WAIT end: tick=%Lu polls=%u result=%r\n",
        GetPerformanceCounter (), (UINT32)(Index + 1), Status));
      return Status;
    }
    if (Index + 1 < Attempts && IntervalUs != 0) {
      Delay (IntervalUs);
    }
  }
  DEBUG ((DEBUG_ERROR, "BKY WAIT timeout: tick=%Lu addr=%lx value=%08x mask=%08x\n",
    GetPerformanceCounter (), (UINT64)Operation->Address, Operation->Value, Operation->Mask));
  return EFI_TIMEOUT;
}
