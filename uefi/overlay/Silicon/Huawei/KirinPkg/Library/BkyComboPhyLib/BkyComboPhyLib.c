// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyComboPhyLib.h>
#include <Library/BkyUsbClockLib.h>
#include <Library/BkyUsbRegLib.h>
#include <BkyUsbDtRegisters.h>
#include <BkyComboTuning.h>
#include <Library/DebugLib.h>
#include <Library/TimerLib.h>

#define TRY(Call) do { \
  DEBUG ((DEBUG_WARN, "BKY COMBO begin: tick=%Lu call=%a\n", GetPerformanceCounter (), #Call)); \
  Status = (Call); \
  DEBUG ((DEBUG_WARN, "BKY COMBO end: tick=%Lu call=%a status=%r\n", GetPerformanceCounter (), #Call, Status)); \
  if (EFI_ERROR (Status)) { return Status; } \
} while (0)
#define WRITE(Array) TRY (BkyUsbRegWrite (Array, sizeof (Array) / sizeof ((Array)[0])))

EFI_STATUS
BkyComboPhyConfigureUsbOnly (BKY_SPMI *Spmi, BKY_CABLE_ORIENTATION Orientation)
{
  EFI_STATUS Status;
  BKY_USB_REG Gen1 = {0xEFA02484, BkyRegMasked, 1, 1};
  BKY_USB_REG Mode = {0xEFA40010, BkyRegWrite, 0, 0};
  CONST BKY_USB_REG Ssc[] = {
    {0xEFA40A80, BkyRegMasked, 0, 2},
    {0xEFA40A80, BkyRegMasked, 0x200, 0x300},
    {0xEFA40A80, BkyRegMasked, 0xC00, 0xC00}
  };
  CONST BKY_USB_REG Hf[] = {
    {0xEFA4002C, BkyRegMasked, 7, 7},
    {0xEFA4002C, BkyRegMasked, 0x38, 0x38}
  };
  (VOID)mBkyUsbSequences;
  if (Spmi == NULL || Spmi->Delay == NULL || (UINTN)Orientation >= BkyCableUnknown) {
    return EFI_INVALID_PARAMETER;
  }
  if (Spmi->Faulted) {
    return EFI_NOT_READY;
  }
  Mode.Value = Orientation == BkyCableNormal ? 3 : 0xB;
  WRITE (mBkyComboCombophyPreUnreset);
  TRY (BkyUsbClockEnable (Spmi, BkyClockComboApb));
  TRY (BkyUsbClockPulseComboAux (Spmi));
  TRY (BkyUsbClockEnable (Spmi, BkyClockComboMcu));
  Spmi->Delay (1000);
  TRY (BkyUsbRegWrite (&Gen1, 1));
  // DP is already quiesced by the caller; never infer that from orientation.
  TRY (BkyUsbRegWrite (&Mode, 1));
  TRY (BkyUsbClockEnable (Spmi, BkyClockComboAux));
  WRITE (Ssc);
  WRITE (Hf);
  WRITE (mBkyComboCombophyPostUnreset);
  WRITE (mBkyComboTuning);
  return EFI_SUCCESS;
}
