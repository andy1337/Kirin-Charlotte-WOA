// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_BOOT_ENTRY_H_
#define BKY_BOOT_ENTRY_H_
#include <Base.h>

#define BKY_ENTRY_MAGIC SIGNATURE_64 ('B', 'K', 'Y', 'E', 'N', 'T', 'R', 'Y')

// Layout shared with Boot/CaptureEntry.S. Not a persistent reset log.
// Caller must reserve this storage before invoking the stackless collector.
typedef struct {
  UINT64 Magic;
  UINT64 Size;
  UINT64 X0;
  UINT64 X1;
  UINT64 X2;
  UINT64 X3;
  UINT64 CapturePc;
  UINT64 CurrentEl;
  UINT64 Mpidr;
  UINT64 Daif;
  UINT64 Sctlr;
  UINT64 CounterFrequency;
  UINT64 MemoryModel;
  UINT64 Version;
} BKY_BOOT_ENTRY;

STATIC_ASSERT (sizeof (BKY_BOOT_ENTRY) == 112, "entry record size");
STATIC_ASSERT (OFFSET_OF (BKY_BOOT_ENTRY, X0) == 16, "entry args offset");
STATIC_ASSERT (OFFSET_OF (BKY_BOOT_ENTRY, CurrentEl) == 56, "entry EL offset");
STATIC_ASSERT (OFFSET_OF (BKY_BOOT_ENTRY, Sctlr) == 80, "entry SCTLR offset");
STATIC_ASSERT (OFFSET_OF (BKY_BOOT_ENTRY, Version) == 104, "entry version offset");

// BkyCaptureEntry uses a private assembly ABI, not an EFIAPI C call:
// x4 = aligned BKY_BOOT_ENTRY *, x0..x3/x30 preserved, x5/x6/NZCV clobbered.
// Enter at nonsecure EL1/EL2, IRQs masked, with a writable identity mapping.

// Written by the BootShim at PcdBkyEntryEvidenceBase + 0x800 after the
// capture record, before branching to the FD. Status is either a completed
// FD copy (with cache maintenance), an in-place load, or a deliberate halt.
#define BKY_SHIM_STATUS_MAGIC  SIGNATURE_64 ('B', 'K', 'Y', 'S', 'H', 'I', 'M', '1')
#define BKY_SHIM_STATUS_NONE            0
#define BKY_SHIM_STATUS_COPIED          1
#define BKY_SHIM_STATUS_IN_PLACE        2
#define BKY_SHIM_STATUS_CODE_CONFLICT   3

typedef struct {
  UINT64 Magic;
  UINT64 Status;
  UINT64 LoadAddress;
  UINT64 PayloadAddress;
} BKY_SHIM_STATUS;

STATIC_ASSERT (sizeof (BKY_SHIM_STATUS) == 32, "shim status size");
#endif
