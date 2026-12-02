// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/IoLib.h>
#include <Library/BkyLogRingLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/PcdLib.h>
#include <Library/PlatformSecLib.h>
#include <Library/PrintLib.h>
#include <Library/SerialPortLib.h>

#include <BkyBootEntry.h>
#include <BkyDisplayHandoff.h>

// Runs on one boot CPU before the MMU and the DXE heap exist. Plain
// SerialPortWrite is used so the evidence also lands in the ring on RELEASE
// targets where DebugLib is null. Nothing here may depend on boot services.
STATIC
VOID
BkySecWrite (CONST CHAR8 *Text)
{
  SerialPortWrite ((UINT8 *)Text, AsciiStrLen (Text));
}

STATIC
VOID
BkyLogEntryEvidence (VOID)
{
  CHAR8           Line[112];
  BKY_BOOT_ENTRY  *Entry;
  BKY_SHIM_STATUS *Shim;

  if (FixedPcdGet64 (PcdBkyEntryEvidenceBase) == 0) {
    return;
  }

  Entry = (BKY_BOOT_ENTRY *)(UINTN)FixedPcdGet64 (PcdBkyEntryEvidenceBase);
  if ((Entry->Magic == BKY_ENTRY_MAGIC) &&
      (Entry->Size == sizeof (BKY_BOOT_ENTRY)) &&
      (Entry->Version == 1))
  {
    BkySecWrite ("BKY HANDOFF: record valid\n");
    AsciiSPrint (
      Line, sizeof (Line),
      "BKY HANDOFF: CurrentEL=0x%lx MPIDR=0x%lx CapturePC=0x%lx\n",
      Entry->CurrentEl, Entry->Mpidr, Entry->CapturePc
      );
    BkySecWrite (Line);
    AsciiSPrint (
      Line, sizeof (Line),
      "BKY HANDOFF: x0=0x%lx x1=0x%lx x2=0x%lx x3=0x%lx\n",
      Entry->X0, Entry->X1, Entry->X2, Entry->X3
      );
    BkySecWrite (Line);
    AsciiSPrint (
      Line, sizeof (Line),
      "BKY HANDOFF: DAIF=0x%lx SCTLR=0x%lx CNTFRQ=0x%lx MMFR0=0x%lx\n",
      Entry->Daif, Entry->Sctlr, Entry->CounterFrequency, Entry->MemoryModel
      );
    BkySecWrite (Line);
  } else {
    AsciiSPrint (
      Line, sizeof (Line),
      "BKY HANDOFF: no valid record (magic=0x%lx size=0x%lx ver=0x%lx)\n",
      Entry->Magic, Entry->Size, Entry->Version
      );
    BkySecWrite (Line);
  }

  Shim = (BKY_SHIM_STATUS *)(UINTN)(FixedPcdGet64 (PcdBkyEntryEvidenceBase) + 0x800);
  if (Shim->Magic == BKY_SHIM_STATUS_MAGIC) {
    AsciiSPrint (
      Line, sizeof (Line),
      "BKY SHIM: status=0x%lx load=0x%lx payload=0x%lx\n",
      Shim->Status, Shim->LoadAddress, Shim->PayloadAddress
      );
    BkySecWrite (Line);
  } else {
    BkySecWrite ("BKY SHIM: no status block\n");
  }
}

// DT logo-buffer plus matching vendor boot log establish a RAM reservation.
// Sample only its first 64 bytes before MMU setup. No pixel writes or DPU MMIO.
// This identifies stored data only; it does not establish active scanout.
STATIC VOID
BkyLogLogoEvidence (VOID)
{
  CONST UINTN Base = 0x34380000;
  volatile CONST UINT8 *Logo = (volatile CONST UINT8 *)Base;
  UINTN Index;
  UINT8 Bytes[8];
  UINTN Byte;
  CHAR8 Line[128];
  BkySecWrite ("BKY DISPLAY RAM begin: base=34380000 reservation=07080000 bytes=64; no MMIO/no pixel writes\n");
  for (Index = 0; Index < 64; Index += 8) {
    for (Byte = 0; Byte < 8; Byte++) { Bytes[Byte] = Logo[Index + Byte]; }
    AsciiSPrint (Line, sizeof (Line),
      "BKY DISPLAY RAM +%02x: %02x %02x %02x %02x %02x %02x %02x %02x\n",
      (UINT32)Index, Bytes[0], Bytes[1], Bytes[2], Bytes[3], Bytes[4], Bytes[5], Bytes[6], Bytes[7]);
    BkySecWrite (Line);
  }
  BkySecWrite ("BKY DISPLAY RAM end: stored bytes are not a validated framebuffer descriptor\n");
}

#include "BkyDisplaySnapshot.h"

VOID
PlatformInitialize (
  VOID
  )
{
  BKY_LOG_RING *Ring;
  UINTN        RegionSize;
  CHAR8        Line[96];

  // SEC owns initialization. DXE SerialPortLib instances only attach.
  if ((FixedPcdGet64 (PcdBkyRamoopsConsoleBase) != 0) &&
      (FixedPcdGet32 (PcdBkyRamoopsConsoleSize) > 12)) {
    VOID *Header = (VOID *)(UINTN)FixedPcdGet64 (PcdBkyRamoopsConsoleBase);
    ZeroMem (Header, 12);
    WriteBackDataCacheRange (Header, 12);
  }

  Ring       = (BKY_LOG_RING *)(UINTN)FixedPcdGet64 (PcdBkyLogBase);
  RegionSize = FixedPcdGet32 (PcdBkyLogSize);

  if ((Ring != NULL) && (RegionSize >= sizeof (BKY_LOG_RING))) {
    BkyLogInitialize (Ring, RegionSize);
    BkySecWrite ("BKY SEC: enter [diag-v46-kdnet]\n");
    AsciiSPrint (Line, sizeof (Line), "BKY build: %a %a\n", __DATE__, __TIME__);
    BkySecWrite (Line);
    if ((FixedPcdGet64 (PcdBkyBootLogBase) != 0) &&
        (FixedPcdGet32 (PcdBkyBootLogSize) >= 20)) {
      volatile UINT32 *Header = (volatile UINT32 *)(UINTN)FixedPcdGet64 (PcdBkyBootLogBase);
      AsciiSPrint (Line, sizeof (Line),
        "BKY loader RAM: sig=%08x previous=%x/%x current=%x/%x\n",
        Header[0], Header[1], Header[2], Header[3], Header[4]);
      BkySecWrite (Line);
    }
    AsciiSPrint (
      Line, sizeof (Line),
      "BKY SEC: log ring at 0x%lx size 0x%lx\n",
      (UINT64)(UINTN)Ring, (UINT64)RegionSize
      );
    BkySecWrite (Line);
  } else {
    // No configured log RAM: SEC banner is the only output and it is lost.
    BkySecWrite ("BKY SEC: log ring disabled\n");
  }

  BkyLogEntryEvidence ();
  BkyLogLogoEvidence ();
  {
    BKY_DISPLAY_HANDOFF *Display = (VOID *)(UINTN)(FixedPcdGet64 (PcdBkyEntryEvidenceBase) + BKY_DISPLAY_RECORD_OFFSET);
    BkyDisplaySnapshot (Display);
    WriteBackDataCacheRange (Display, sizeof (*Display));
    MemoryFence ();
  }
}
