// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyUsb2PhyLib.h>
#include <Library/BkyUsbClockLib.h>
#include <BkyUsbDtRegisters.h>

#define WRITE(Array) do { \
  Status = BkyUsbRegWrite (Array, sizeof (Array) / sizeof ((Array)[0])); \
  if (EFI_ERROR (Status)) { return Status; } \
} while (0)
#define CLOCK(Id) do { \
  Status = BkyUsbClockEnable (Spmi, Id); \
  if (EFI_ERROR (Status)) { return Status; } \
} while (0)

EFI_STATUS
BkyUsb2PhyPrepare (BKY_SPMI *Spmi)
{
  EFI_STATUS Status;
  BOOLEAN Needed;
  // Retain references for the generated factual index, without executing it.
  (VOID)mBkyUsbSequences;
  if (Spmi == NULL || Spmi->Delay == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (Spmi->Faulted) {
    return EFI_NOT_READY;
  }
  // Linux probe unresets misc before multi_usb_misc_ctrl_init is called.
  // Include that probe-time operation: following only the PHY init omits it.
  WRITE (mBkyMiscMiscCtrlUnreset);
  Status = BkyUsbRegWait (mBkyMiscMiscCtrlIsUnreset, 1000, 1, Spmi->Delay);
  if (EFI_ERROR (Status)) { return Status; }
  CLOCK (BkyClockMiscApb);
  CLOCK (BkyClockMiscAxi);
  // Captured DT has no extra APB/system unreset, memory-power or SMMU tuples.
  WRITE (mBkyMiscExitNocPowerIdle);
  Status = BkyUsbRegWait (mBkyMiscExitNocPowerIdleack, 1000, 1, Spmi->Delay);
  if (EFI_ERROR (Status)) { return Status; }
  WRITE (mBkyMiscInitRegcfgs);
  Status = BkyUsbRegTest (mBkyMiscSpMemoryNeedConfig, &Needed);
  if (EFI_ERROR (Status)) { return Status; }
  if (Needed) { WRITE (mBkyMiscSpMemoryConfig); }
  Status = BkyUsbRegTest (mBkyMiscTpMemoryNeedConfig, &Needed);
  if (EFI_ERROR (Status)) { return Status; }
  if (Needed) { WRITE (mBkyMiscTpMemoryConfig); }
  CLOCK (BkyClockPhyRef);
  CLOCK (BkyClockPhyApb);
  WRITE (mBkyUsb2PhyUnreset);
  WRITE (mBkyUsb2VbusValid);
  WRITE (mBkyUsb2DeviceEyeParam);
  return EFI_SUCCESS;
}
