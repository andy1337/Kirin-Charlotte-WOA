// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyLogRingLib.h>

#define BKY_LOG_MAGIC  0x4C594B42U
#define BKY_LOG_VERSION  1U

VOID
BkyLogInitialize (BKY_LOG_RING *Ring, UINTN RegionSize)
{
  if ((Ring == NULL) || (RegionSize <= sizeof (*Ring))) {
    return;
  }

  Ring->Magic    = 0;
  Ring->Version  = BKY_LOG_VERSION;
  Ring->Capacity = RegionSize - sizeof (*Ring);
  Ring->Written  = 0;
  Ring->Magic    = BKY_LOG_MAGIC;
}

BOOLEAN
BkyLogValid (CONST BKY_LOG_RING *Ring, UINTN RegionSize)
{
  return (BOOLEAN)((Ring != NULL) && (RegionSize > sizeof (*Ring)) &&
                   (Ring->Magic == BKY_LOG_MAGIC) &&
                   (Ring->Version == BKY_LOG_VERSION) &&
                   (Ring->Capacity == RegionSize - sizeof (*Ring)));
}

UINTN
BkyLogWrite (BKY_LOG_RING *Ring, UINTN RegionSize, CONST UINT8 *Data, UINTN Size)
{
  UINTN Index;

  if (!BkyLogValid (Ring, RegionSize) || (Data == NULL) ||
      ((UINT64)Size > (~(UINT64)0 - Ring->Written))) {
    return 0;
  }

  for (Index = 0; Index < Size; Index++) {
    Ring->Data[Ring->Written % Ring->Capacity] = Data[Index];
    Ring->Written++;
  }

  return Size;
}

UINTN
BkyLogPeek (CONST BKY_LOG_RING *Ring, UINTN RegionSize, UINT64 *Cursor,
            UINT64 *Lost, UINT8 *Data, UINTN Size)
{
  UINT64 Oldest;
  UINTN  Count;

  if (!BkyLogValid (Ring, RegionSize) || (Cursor == NULL) ||
      (Lost == NULL) || (Data == NULL) || (*Cursor > Ring->Written)) {
    return 0;
  }

  Oldest = (Ring->Written > Ring->Capacity) ? Ring->Written - Ring->Capacity : 0;
  if (*Cursor < Oldest) {
    // Report loss for this peek; caller commits cursor/loss after USB completion.
    *Lost = Oldest - *Cursor;
    *Cursor = Oldest;
  } else {
    *Lost = 0;
  }

  Count = (UINTN)(((Ring->Written - *Cursor) < Size) ? Ring->Written - *Cursor : Size);
  for (UINTN Index = 0; Index < Count; Index++) {
    Data[Index] = Ring->Data[(*Cursor + Index) % Ring->Capacity];
  }

  return Count;
}
