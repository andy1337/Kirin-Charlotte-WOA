// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_FFA_LIB_H_
#define BKY_FFA_LIB_H_
#include <Uefi.h>

// Single boot CPU, serialized calls only. No RX/TX mapping or shared memory.
// Destination is board evidence, never inferred from a service number.
typedef struct {
  UINT16 Source;
  UINT16 Destination;
  BOOLEAN Ready;
  INT32 LastError;
} BKY_FFA_CONTEXT;

EFI_STATUS BkyFfaInitialize (BKY_FFA_CONTEXT *Context, UINT16 Destination);
// Returns transport status; Reply contains the unmodified 32-bit service
// payload. A transport success does not assert that secure USB setup succeeded.
// On interrupted execution exhaustion Context becomes unusable until recovery;
// do not retry the original request while its secure execution is outstanding.
EFI_STATUS BkyFfaUsbTzpc (BKY_FFA_CONTEXT *Context, UINT32 Reply[5]);
// Original JUN driver platform request to assign RC0's register window to
// normal-world software. Only RC0; never requests TBU or MID-auth bypass.
EFI_STATUS BkyFfaPcie0Registers (BKY_FFA_CONTEXT *Context, UINT32 Reply[5]);
// Original kernel's PCIe0 SMMU register assignment (smmuid3), for operating
// a translated DMA domain. No arbitrary FID/index API and no bypass service.
EFI_STATUS BkyFfaPcie0SmmuRegisters (BKY_FFA_CONTEXT *Context, UINT32 Reply[5]);
#endif
