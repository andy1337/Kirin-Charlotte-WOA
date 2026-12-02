// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_DISPLAY_HANDOFF_H
#define BKY_DISPLAY_HANDOFF_H
#define BKY_DISPLAY_MAGIC 0x594B5047U
#define BKY_DISPLAY_RECORD_OFFSET 0xA00
// Stored within the already reserved entry-evidence page; Magic published last.
typedef struct {
  UINT32 Magic;
  UINT32 Version;
  UINT64 Base;
  UINT64 Size;
  UINT32 Width;
  UINT32 Height;
  UINT32 Stride;
  UINT32 DmaFormat;
} BKY_DISPLAY_HANDOFF;
#endif
