// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyUsbClockLib.h>
#include <Library/BkyUsbRegLib.h>

// Facts cross-checked against char-cs providers and the captured USB wrapper IDs.
STATIC CONST struct {
  UINT32 Offset;
  UINT32 Mask;
  BOOLEAN ReferenceParent;
  BOOLEAN BusParent;
} mLeaf[] = {
  {0, 0x20000000, FALSE, FALSE}, {0, 0x2000, FALSE, TRUE},
  {0, 0x40000, TRUE, FALSE}, {0, 4, TRUE, FALSE},
  {0, 0x4000000, FALSE, TRUE}, {0, 0x800000, TRUE, FALSE},
  {0x10, 0x100, FALSE, TRUE}, {0, 0x400, TRUE, FALSE},
  {0, 0x800, TRUE, FALSE}, {0, 0x40, FALSE, TRUE},
  {0, 0x100, FALSE, TRUE}, {0, 0x400000, FALSE, TRUE}
};

STATIC EFI_STATUS
Gate (BKY_SPMI *Spmi, UINTN Address, UINT32 Mask, BOOLEAN Hiword)
{
  EFI_STATUS Status;
  BKY_USB_REG Write = {Address, Hiword ? BkyRegHiword : BkyRegWrite, Mask, Mask};
  BKY_USB_REG Check = {Hiword ? Address : Address + 8, BkyRegCompare, Mask, Mask};
  Status = BkyUsbRegWrite (&Write, 1);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  return BkyUsbRegWait (&Check, 1000, 1, Spmi->Delay);
}

STATIC EFI_STATUS
Reference (BKY_SPMI *Spmi, BOOLEAN Divided)
{
  EFI_STATUS Status;
  UINT8 Value;
  Status = BkySpmiRead8 (Spmi, 9, 0x48, &Value);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  if ((Value & 1) == 0) {
    Status = BkySpmiWrite8 (Spmi, 9, 0x48, (UINT8)(Value | 1));
    if (EFI_ERROR (Status)) {
      return Status;
    }
    Status = BkySpmiRead8 (Spmi, 9, 0x48, &Value);
    if (EFI_ERROR (Status)) {
      return Status;
    }
    if ((Value & 1) == 0) {
      return EFI_DEVICE_ERROR;
    }
  }
  return Divided ? Gate (Spmi, 0xEFB020A8, 4, TRUE) : EFI_SUCCESS;
}

EFI_STATUS
BkyUsbClockEnable (BKY_SPMI *Spmi, BKY_USB_CLOCK Clock)
{
  EFI_STATUS Status;
  if (Spmi == NULL || Spmi->Delay == NULL || (UINTN)Clock >= BkyClockCount) {
    return EFI_INVALID_PARAMETER;
  }
  if (Spmi->Faulted) {
    return EFI_NOT_READY;
  }
  if (Clock == BkyClockBus || mLeaf[Clock].BusParent) {
    Status = Gate (Spmi, 0xFFB8570C, 0x1000, TRUE);
    if (EFI_ERROR (Status)) {
      return Status;
    }
    Status = Gate (Spmi, 0xFFB85040, 2, FALSE);
    if (EFI_ERROR (Status) || Clock == BkyClockBus) {
      return Status;
    }
  }
  if (mLeaf[Clock].ReferenceParent) {
    Status = Reference (Spmi, Clock != BkyClockComboAux);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }
  return Gate (Spmi, 0xEFB02000 + mLeaf[Clock].Offset, mLeaf[Clock].Mask, FALSE);
}

EFI_STATUS
BkyUsbClockSetBusRate (BOOLEAN High)
{
  BKY_USB_REG Write = {0xFFB85710, BkyRegHiword, High ? 0 : 0x100, 0x300};
  return BkyUsbRegWrite (&Write, 1);
}

EFI_STATUS
BkyUsbClockPulseComboAux (BKY_SPMI *Spmi)
{
  EFI_STATUS Status;
  BOOLEAN Off;
  BKY_USB_REG Check = {0xEFB02008, BkyRegCompare, 0, 0x800000};
  BKY_USB_REG Disable = {0xEFB02004, BkyRegWrite, 0x800000, 0x800000};
  if (Spmi == NULL || Spmi->Delay == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (Spmi->Faulted) {
    return EFI_NOT_READY;
  }
  Status = BkyUsbRegTest (&Check, &Off);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  if (!Off) {
    return EFI_NOT_READY; // Never disable a leaf inherited from another user.
  }
  Status = BkyUsbClockEnable (Spmi, BkyClockComboAux);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = BkyUsbRegWrite (&Disable, 1);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  return BkyUsbRegWait (&Check, 1000, 1, Spmi->Delay);
}
