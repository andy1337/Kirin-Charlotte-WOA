// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_BOOT_LOG_LIB_H_
#define BKY_BOOT_LOG_LIB_H_
#include <Base.h>

// Append only to a validated vendor RAM log, preserving both live streams.
// No initialization, wrapping, flash, MMIO, allocation, or runtime services.
// Caller proves the region's mapping/ownership, serializes on one boot CPU,
// and supplies cache clean + completion ordering for each published range.
typedef VOID (*BKY_BOOT_LOG_FLUSH)(VOID *Address, UINTN Size);
UINTN BkyBootLogAppend (VOID *Region, UINTN RegionSize,
                       CONST UINT8 *Data, UINTN Count, BKY_BOOT_LOG_FLUSH Flush);
#endif
