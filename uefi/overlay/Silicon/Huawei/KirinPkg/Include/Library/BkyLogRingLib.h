// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_LOG_RING_LIB_H_
#define BKY_LOG_RING_LIB_H_
#include <Base.h>

// Caller supplies a reserved, shared, identity-mapped region. Single boot CPU:
// callers serialize access and prevent interrupt reentry. No runtime guarantee.
// Initialize exactly once from SEC; DXE attaches without reinitializing.
// Reader cursor advances only after USB transfer completion.
typedef struct {
  UINT32 Magic;
  UINT32 Version;
  UINT64 Capacity;
  UINT64 Written;
  UINT8  Data[];
} BKY_LOG_RING;

VOID BkyLogInitialize (BKY_LOG_RING *Ring, UINTN RegionSize);
BOOLEAN BkyLogValid (CONST BKY_LOG_RING *Ring, UINTN RegionSize);
UINTN BkyLogWrite (BKY_LOG_RING *Ring, UINTN RegionSize, CONST UINT8 *Data, UINTN Size);
UINTN BkyLogPeek (CONST BKY_LOG_RING *Ring, UINTN RegionSize, UINT64 *Cursor,
                 UINT64 *Lost, UINT8 *Data, UINTN Size);
#endif
