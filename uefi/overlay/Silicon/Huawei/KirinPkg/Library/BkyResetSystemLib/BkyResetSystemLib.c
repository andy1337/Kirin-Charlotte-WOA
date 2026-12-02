// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <IndustryStandard/ArmStdSmc.h>
#include <Library/ArmMonitorLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/ResetSystemLib.h>
#ifdef BKY_RESET_RUNTIME
#include <Library/ArmSmcLib.h>
#include "BkyPowerHoldRuntime.h"
#endif

// Boot-only instance: no Boot Services, MMIO, console, stored pointers or
// allocations. The separate runtime instance adds virtual-map-aware PS_HOLD.
// The board DSC selects HVC, as does the captured PSCI DT node.
// Every SMCCC argument is initialized, including reserved arguments/cookie.
// This is PSCI plumbing, not yet a validated board-level SYSTEM_OFF path.
STATIC UINTN BkyPsci(UINTN Function, UINTN Argument)
{
#ifdef BKY_RESET_RUNTIME
  // Native dfx_psci_reset() uses SMC for a system reset. CPU_ON's HVC
  // conduit does not imply HVC for the board-wide reset. Preserve the
  // physically verified HVC-return/PS_HOLD shutdown sequence.
  if(Function!=ARM_SMC_ID_PSCI_SYSTEM_OFF) {
    ARM_SMC_ARGS Smc;
    ZeroMem(&Smc,sizeof(Smc));Smc.Arg0=Function;Smc.Arg1=Argument;
    ArmCallSmc(&Smc);return Smc.Arg0;
  }
#endif
  ARM_MONITOR_ARGS Args;
  ZeroMem(&Args,sizeof(Args)); Args.Arg0=Function; Args.Arg1=Argument;
  ArmMonitorCall(&Args);
  return Args.Arg0;
}
RETURN_STATUS EFIAPI BkyResetSystemLibConstructor(VOID)
{
#ifdef BKY_RESET_RUNTIME
  // Failure must not prevent installation of the working PSCI reset service.
  BkyPowerHoldInitialize();
#endif
  return EFI_SUCCESS;
}
VOID EFIAPI ResetCold(VOID) {
#ifdef BKY_RESET_RUNTIME
  BkyPrepareNativeReset();
#endif
  BkyPsci(ARM_SMC_ID_PSCI_SYSTEM_RESET,0);
}
VOID EFIAPI ResetWarm(VOID)
{
#ifdef BKY_RESET_RUNTIME
  BkyPrepareNativeReset();
#endif
  if (BkyPsci(ARM_SMC_ID_PSCI_FEATURES,ARM_SMC_ID_PSCI_SYSTEM_RESET2_AARCH64)==ARM_SMC_PSCI_RET_SUCCESS) {
    BkyPsci(ARM_SMC_ID_PSCI_SYSTEM_RESET2_AARCH64,0);
  }
  // Any return from RESET2 means reset did not complete, even when FEATURES
  // claimed support. Keep the known SYSTEM_RESET fallback in that case too.
  ResetCold();
}
VOID EFIAPI ResetShutdown(VOID)
{
  BkyPsci(ARM_SMC_ID_PSCI_SYSTEM_OFF,0);
#ifdef BKY_RESET_RUNTIME
  // Standard SYSTEM_OFF is not established on this board. If it returns,
  // use the native board's powerhold sequence, only with valid runtime MMIO.
  // Once the native powerhold sequence is issued, remain here until the
  // rails fall. Returning would let HalReturnToFirmware fall through from
  // HalpShutdown into HalpReboot, racing the PMIC power-off transition.
  // Native dfx_powerhold_pulldown() is likewise non-returning.
  if (BkyPowerHoldShutdown()) CpuDeadLoop();
#endif
}
VOID EFIAPI ResetPlatformSpecific(IN UINTN DataSize, IN VOID *ResetData)
{
  (VOID)DataSize; (VOID)ResetData; ResetCold();
}
VOID EFIAPI ResetSystem(IN EFI_RESET_TYPE Type, IN EFI_STATUS Status,
                        IN UINTN Size, IN VOID *Data OPTIONAL)
{
  (VOID)Status;
  switch (Type) {
    case EfiResetCold: ResetCold(); break;
    case EfiResetWarm: ResetWarm(); break;
    case EfiResetShutdown: ResetShutdown(); break;
    case EfiResetPlatformSpecific: ResetPlatformSpecific(Size,Data); break;
    default: break;
  }
}
