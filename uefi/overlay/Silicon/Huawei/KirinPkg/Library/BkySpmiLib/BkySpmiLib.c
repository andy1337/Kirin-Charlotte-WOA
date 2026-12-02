// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkySpmiLib.h>
#include <Library/IoLib.h>
#include <Library/DebugLib.h>
#include <Library/TimerLib.h>

#define BKY_SPMI_BASE  0xFB210000U
#define BKY_CHANNEL   (2U * 0x300U)
#define BKY_COMMAND   (BKY_SPMI_BASE + BKY_CHANNEL + 0x100U)
#define BKY_WRITE     (BKY_SPMI_BASE + BKY_CHANNEL + 0x104U)

EFI_STATUS
BkySpmiInitialize (BKY_SPMI *Context, BKY_SPMI_DELAY Delay)
{
  if (Context == NULL || Delay == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  Context->Delay = Delay;
  Context->Faulted = FALSE;
  Context->Quiet = FALSE;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS
Transfer (BKY_SPMI *Context, UINT8 Slave, UINT16 Register, BOOLEAN Write, UINT8 *Value)
{
  UINT32 Status;
  UINT32 Command;
  UINTN Attempt;
  UINTN StatusAddress;
  if (Context == NULL || Context->Delay == NULL || Slave > 15 || Value == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (Context->Faulted) {
    return EFI_NOT_READY;
  }
  // Controller opcodes: extended-long read=6, write=5; byte-count minus one=0.
  Command = 0x80000000U | ((Write ? 5U : 6U) << 24) |
    ((UINT32)Slave << 16) | Register;
  StatusAddress = BKY_SPMI_BASE + BKY_CHANNEL + 0x200U + Slave * 0x20U;
  if (!Context->Quiet) DEBUG ((DEBUG_WARN, "BKY SPMI begin: tick=%Lu sid=%u reg=%04x write=%u\n",
    GetPerformanceCounter (), Slave, Register, Write));
  if (Write) {
    // FIFO bytes occupy the most significant lanes (vendor byte-swap format).
    MmioWrite32 (BKY_WRITE, (UINT32)*Value << 24);
  }
  MmioWrite32 (BKY_COMMAND, Command);
  for (Attempt = 0; Attempt < 1000; Attempt++) {
    Status = MmioRead32 (StatusAddress);
    if ((Status & 1U) != 0) {
      if (!Context->Quiet) DEBUG ((DEBUG_WARN, "BKY SPMI end: tick=%Lu polls=%u raw=%08x\n",
        GetPerformanceCounter (), (UINT32)(Attempt + 1), Status));
      if ((Status & 4U) != 0) {
        return EFI_DEVICE_ERROR;
      }
      if (!Write) {
        *Value = (UINT8)(MmioRead32 (StatusAddress + 4) >> 24);
      }
      return EFI_SUCCESS;
    }
    Context->Delay (1);
  }
  DEBUG ((DEBUG_ERROR, "BKY SPMI timeout: tick=%Lu sid=%u reg=%04x raw=%08x\n",
    GetPerformanceCounter (), Slave, Register, Status));
  Context->Faulted = TRUE;
  return EFI_TIMEOUT;
}

EFI_STATUS
BkySpmiRead8 (BKY_SPMI *Context, UINT8 Slave, UINT16 Register, UINT8 *Value)
{
  return Transfer (Context, Slave, Register, FALSE, Value);
}

EFI_STATUS
BkySpmiWrite8 (BKY_SPMI *Context, UINT8 Slave, UINT16 Register, UINT8 Value)
{
  return Transfer (Context, Slave, Register, TRUE, &Value);
}
