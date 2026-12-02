// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_CDC_LIB_H_
#define BKY_CDC_LIB_H_
#include <Uefi.h>
#include <IndustryStandard/Usb.h>
#include <Library/BkyLogRingLib.h>

// Single serialized boot-CPU context. EP0 adapter calls ClassRequest only after
// receiving the complete OUT data stage; it must cancel that stage on new SETUP.
typedef struct {
  UINT8 LineCoding[7];
  UINT16 ControlLines;
  BOOLEAN Configured;
  BOOLEAN Pending;
  UINT64 Cursor;
  UINT64 Lost;
  UINT64 Token;
  UINT64 PendingCursor;
  UINT64 PendingLost;
  UINTN PendingSize;
} BKY_CDC_STATE;

VOID BkyCdcInitialize (BKY_CDC_STATE *State);
VOID BkyCdcSetConfigured (BKY_CDC_STATE *State, BOOLEAN Configured);
// ReplySize is input capacity and output response/required size.
EFI_STATUS BkyCdcClassRequest (BKY_CDC_STATE *State, CONST USB_DEVICE_REQUEST *Request,
                               CONST UINT8 *OutData, UINTN OutSize, UINT8 *Reply, UINTN *ReplySize);
EFI_STATUS BkyCdcPrepareTx (BKY_CDC_STATE *State, CONST BKY_LOG_RING *Ring, UINTN RegionSize,
                            UINT8 *Buffer, UINTN *Size, UINT64 *Token);
EFI_STATUS BkyCdcCompleteTx (BKY_CDC_STATE *State, UINT64 Token, BOOLEAN Success, UINTN Sent);
UINTN BkyCdcSerialStateNotification (CONST BKY_CDC_STATE *State, UINT8 *Buffer, UINTN Size);
UINTN BkyCdcConfigDescriptor (BOOLEAN HighSpeed, BOOLEAN OtherSpeed, UINT8 *Buffer, UINTN Size);
#endif
