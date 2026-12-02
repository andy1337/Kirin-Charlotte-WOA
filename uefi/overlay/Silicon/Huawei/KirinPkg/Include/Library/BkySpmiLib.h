// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_SPMI_LIB_H_
#define BKY_SPMI_LIB_H_
#include <Uefi.h>
typedef VOID (*BKY_SPMI_DELAY)(UINTN Microseconds);
typedef struct {
  BKY_SPMI_DELAY Delay;
  BOOLEAN Faulted;
  BOOLEAN Quiet; // Suppress successful per-transfer trace for bounded key polling.
} BKY_SPMI;
// Captured BKY controller FB210000/channel 2 only. Caller owns mapping, clock,
// security and serialization on the boot CPU; initialization performs no MMIO.
// Reinitialization after timeout requires external controller recovery first.
EFI_STATUS BkySpmiInitialize (BKY_SPMI *Context, BKY_SPMI_DELAY Delay);
// One-byte extended-long commands. Output is unchanged on failed reads.
// Timeout faults the context: an unfinished command must not be overwritten.
EFI_STATUS BkySpmiRead8 (BKY_SPMI *Context, UINT8 Slave, UINT16 Register, UINT8 *Value);
EFI_STATUS BkySpmiWrite8 (BKY_SPMI *Context, UINT8 Slave, UINT16 Register, UINT8 Value);
#endif
