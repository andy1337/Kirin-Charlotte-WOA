// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_UFS_NOP_TRANSPORT_H_
#define BKY_UFS_NOP_TRANSPORT_H_
#include <Library/BkyUfsReadLib.h>
// One-shot private-list transport. Caller supplies private aligned DMA memory
// and callbacks with cache/DMA/address-translation semantics proven on hardware.
// NOP never addresses a LUN. Probe API only allows fixed LUN3 data-in commands.
// Neither interface writes storage or changes HCE/UIC/link state.
typedef struct {
 VOID *Context;
 UINT32 (*Read)(VOID *Context, UINT32 Offset);
 VOID (*Write)(VOID *Context, UINT32 Offset, UINT32 Value);
 VOID (*Delay)(VOID *Context, UINTN Us);
 VOID (*SyncForDevice)(VOID *Context);
 VOID (*SyncForCpu)(VOID *Context);
 EFI_PHYSICAL_ADDRESS ListDma;
 BOOLEAN Faulted;
 BOOLEAN Submitted;
 BOOLEAN Restored;
} BKY_UFS_NOP_TRANSPORT;
EFI_STATUS BkyUfsSubmitNop (BKY_UFS_NOP_TRANSPORT *Transport, UTP_TRD *Descriptor,
 UINT8 *Command, UINTN CommandSize, UINT8 Tag);
// Faulted/submitted without Restored means descriptor/command memory MUST remain
// pinned: controller ownership is unresolved. Never free/reuse DMA after timeout.
EFI_STATUS BkyUfsSubmitProbe (BKY_UFS_NOP_TRANSPORT *Transport, UTP_TRD *Descriptor,
 UINT8 *Command, UINTN CommandSize, UINT8 Tag, BOOLEAN Gpt);
EFI_STATUS BkyUfsSubmitBlockRead (BKY_UFS_NOP_TRANSPORT *T, UTP_TRD *D,
 UINT8 *Command, UINTN Size, UINT8 Tag, UINT64 Lba);
#endif
