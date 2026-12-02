// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Base.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BkyLogRingLib.h>
#include <Library/BkyBootLogLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/PcdLib.h>
#include <Library/SerialPortLib.h>

// Single boot CPU. SEC owns initialization; attaching never erases early logs.
// The USB timer snapshots the ring under the same local IRQ exclusion.
// No USB, allocation, debug printing or host wait may occur in this library.
//
// Every write is mirrored into the kernel ramoops console zone (captured DT
// pstore-mem, console sub-buffer) in the persistent_ram format the Linux
// pstore driver collects at its next probe: {u32 sig; u32 start; u32 size;
// u8 data[]}. Data is cleaned before publishing updated indices. The two
// index fields are not an atomic transaction: reset during publication can
// leave a record Linux rejects. No cold-reset retention guarantee. Writes
// stop at the zone capacity (no wrap):
// early SEC evidence is never overwritten by later DXE chatter. Cache lines
// are cleaned after each append because a warm reset must not lose them.

#define RAMOOPS_CONSOLE_SIG  0x43474244u // PERSISTENT_RAM_SIG, sig=0 zones
#define RAMOOPS_HEADER_SIZE  12
STATIC volatile BOOLEAN mBootLogActive;

STATIC VOID
BkyBootLogFlush (VOID *Address, UINTN Size)
{
  WriteBackDataCacheRange (Address, Size);
  MemoryFence ();
}

typedef struct {
  volatile UINT32 Sig;
  volatile UINT32 Start;
  volatile UINT32 Size;
} BKY_RAMOOPS_HEADER;

STATIC
VOID
BkyMirrorInit (VOID)
{
  BKY_RAMOOPS_HEADER *Header;

  if (FixedPcdGet64 (PcdBkyRamoopsConsoleBase) == 0 ||
      FixedPcdGet32 (PcdBkyRamoopsConsoleSize) <= RAMOOPS_HEADER_SIZE) {
    return;
  }

  Header = (BKY_RAMOOPS_HEADER *)(UINTN)FixedPcdGet64 (PcdBkyRamoopsConsoleBase);
  // Each image links its own SerialPortLib. Attach to the SEC-owned record
  // rather than erasing it when another DXE image writes for the first time.
  if ((Header->Sig == RAMOOPS_CONSOLE_SIG) &&
      (Header->Size <= FixedPcdGet32 (PcdBkyRamoopsConsoleSize) - RAMOOPS_HEADER_SIZE) &&
      (Header->Start == Header->Size)) {
    return;
  }
  // Invalidate first: a previous session's record must not be misread while
  // this boot's header is being set up.
  Header->Sig = 0;
  Header->Start = 0;
  Header->Size = 0;
  WriteBackDataCacheRange (Header, RAMOOPS_HEADER_SIZE);
  Header->Sig = RAMOOPS_CONSOLE_SIG;
  WriteBackDataCacheRange (Header, RAMOOPS_HEADER_SIZE);
  MemoryFence ();
}

STATIC
VOID
BkyMirrorAppend (CONST UINT8 *Data, UINTN Count)
{
  BKY_RAMOOPS_HEADER *Header;
  UINTN Capacity;
  UINTN Size;
  UINTN Used;
  UINT8 *Target;

  if ((FixedPcdGet64 (PcdBkyRamoopsConsoleBase) == 0) ||
      (FixedPcdGet32 (PcdBkyRamoopsConsoleSize) <= RAMOOPS_HEADER_SIZE)) {
    return;
  }
  BkyMirrorInit ();

  Header   = (BKY_RAMOOPS_HEADER *)(UINTN)FixedPcdGet64 (PcdBkyRamoopsConsoleBase);
  Capacity = FixedPcdGet32 (PcdBkyRamoopsConsoleSize) - RAMOOPS_HEADER_SIZE;
  Size     = Header->Size;
  if (Size >= Capacity) {
    return;
  }
  Used = Capacity - Size;
  if (Count > Used) {
    Count = Used;
  }

  Target = (UINT8 *)(UINTN)(FixedPcdGet64 (PcdBkyRamoopsConsoleBase) + RAMOOPS_HEADER_SIZE + Size);
  CopyMem (Target, Data, Count);
  WriteBackDataCacheRange (Target, Count);
  MemoryFence (); // Publish record bytes before persistent_ram indices.

  // Linux persistent_ram interprets Start as the next write position.
  // This mirror never wraps; start == size, including a full buffer.
  Header->Start = (UINT32)(Size + Count);
  Header->Size = (UINT32)(Size + Count);
  WriteBackDataCacheRange (Header, RAMOOPS_HEADER_SIZE);
  MemoryFence ();
}

RETURN_STATUS EFIAPI
SerialPortInitialize (VOID)
{
  BOOLEAN Interrupts;
  BOOLEAN Valid;
  Interrupts = SaveAndDisableInterrupts ();
  Valid = BkyLogValid ((BKY_LOG_RING *)(UINTN)FixedPcdGet64 (PcdBkyLogBase),
    FixedPcdGet32 (PcdBkyLogSize));
  SetInterruptState (Interrupts);
  return Valid ? RETURN_SUCCESS : RETURN_NOT_READY;
}

UINTN EFIAPI
SerialPortWrite (UINT8 *Buffer, UINTN NumberOfBytes)
{
  UINTN Written = 0;
  UINTN Chunk;
  UINTN Count;
  BOOLEAN Interrupts;
  if (Buffer == NULL) {
    return 0;
  }
  while (Written < NumberOfBytes) {
    Chunk = NumberOfBytes - Written;
    if (Chunk > 256) {
      Chunk = 256;
    }
    Interrupts = SaveAndDisableInterrupts ();
    Count = BkyLogWrite ((BKY_LOG_RING *)(UINTN)FixedPcdGet64 (PcdBkyLogBase),
      FixedPcdGet32 (PcdBkyLogSize), Buffer + Written, Chunk);
    BkyMirrorAppend (Buffer + Written, Count);
    // Persist the primary channel before touching a second firmware-owned
    // region. If that access faults, the same image's exception logger must
    // not recursively retry it. This is a recursion guard, not fault recovery.
    if (!mBootLogActive) {
      mBootLogActive = TRUE;
      MemoryFence ();
      BkyBootLogAppend ((VOID *)(UINTN)FixedPcdGet64 (PcdBkyBootLogBase),
        FixedPcdGet32 (PcdBkyBootLogSize), Buffer + Written, Chunk, BkyBootLogFlush);
      MemoryFence ();
      mBootLogActive = FALSE;
    }
    SetInterruptState (Interrupts);
    Written += Count;
    if (Count != Chunk) {
      break;
    }
  }
  return Written;
}

UINTN EFIAPI
SerialPortRead (UINT8 *Buffer, UINTN NumberOfBytes)
{
  return 0; // Output-only bring-up channel.
}

BOOLEAN EFIAPI
SerialPortPoll (VOID)
{
  return FALSE;
}

RETURN_STATUS EFIAPI
SerialPortSetControl (UINT32 Control)
{
  return RETURN_UNSUPPORTED;
}

RETURN_STATUS EFIAPI
SerialPortGetControl (UINT32 *Control)
{
  return Control == NULL ? RETURN_INVALID_PARAMETER : RETURN_UNSUPPORTED;
}

RETURN_STATUS EFIAPI
SerialPortSetAttributes (UINT64 *BaudRate, UINT32 *ReceiveFifoDepth, UINT32 *Timeout,
                        EFI_PARITY_TYPE *Parity, UINT8 *DataBits, EFI_STOP_BITS_TYPE *StopBits)
{
  return RETURN_UNSUPPORTED; // CDC host line coding is managed by the DXE adapter.
}
