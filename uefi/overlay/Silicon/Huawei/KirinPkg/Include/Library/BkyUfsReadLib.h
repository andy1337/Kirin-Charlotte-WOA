// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_UFS_READ_LIB_H_
#define BKY_UFS_READ_LIB_H_
#include <Uefi.h>
#include <IndustryStandard/UfsHci.h>
// Wire codec only: no controller/DMA/partition access. Callers establish
// transport ownership and validate the SCSI result/sense before parsing data.
typedef struct {
  UINT64 LastBlock;
  UINT32 BlockSize;
  BOOLEAN Valid;
} BKY_UFS_CAPACITY;
EFI_STATUS BkyUfsParseCapacity (CONST UINT8 *Data, UINTN Size, BOOLEAN Capacity16, BKY_UFS_CAPACITY *Capacity);
EFI_STATUS BkyUfsBuildRead (CONST BKY_UFS_CAPACITY *Capacity, UINT64 Lba, UINT32 Blocks,
  UINTN BufferSize, UINT8 Cdb[16], UINT8 *CdbLength, UINTN *TransferBytes);
// Standard UFSHCI NOP preparation/validation only; does not ring a doorbell.
// Command allocation must be private, mapped and 128-byte aligned by caller.
EFI_STATUS BkyUfsBuildNop (EFI_PHYSICAL_ADDRESS CommandDma, UINT8 Tag,
  UTP_TRD *Descriptor, UINT8 *Command, UINTN CommandSize);
EFI_STATUS BkyUfsValidateNop (CONST UTP_TRD *Descriptor, CONST UINT8 *Command,
  UINTN CommandSize, UINT8 Tag);
// Restricted LUN3 probe: READ CAPACITY(16), or exactly GPT LBA1/one 4KiB block.
EFI_STATUS BkyUfsBuildProbe (EFI_PHYSICAL_ADDRESS CommandDma, EFI_PHYSICAL_ADDRESS DataDma,
 BOOLEAN Gpt, UINT8 Tag, UTP_TRD *D, UINT8 *Command, UINTN Size);
EFI_STATUS BkyUfsValidateProbe (CONST UTP_TRD *D, CONST UINT8 *Command, UINTN Size, UINT8 Tag);
EFI_STATUS BkyUfsBuildBlockRead (EFI_PHYSICAL_ADDRESS CommandDma, EFI_PHYSICAL_ADDRESS DataDma,
 UINT64 Lba, UINT8 Tag, UTP_TRD *D, UINT8 *Command, UINTN Size);
#endif
