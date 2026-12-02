// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyCdcLib.h>

VOID
BkyCdcInitialize (BKY_CDC_STATE *State)
{
  UINTN Index;
  UINT8 *Bytes = (UINT8 *)State;
  for (Index = 0; Index < sizeof (*State); Index++) {
    Bytes[Index] = 0;
  }
  // 115200 baud, one stop bit, no parity, eight data bits.
  State->LineCoding[0] = 0x00;
  State->LineCoding[1] = 0xC2;
  State->LineCoding[2] = 0x01;
  State->LineCoding[6] = 8;
}

VOID
BkyCdcSetConfigured (BKY_CDC_STATE *State, BOOLEAN Configured)
{
  State->Configured = Configured;
  State->ControlLines = 0;
  State->Pending = FALSE;
  // Do not reset Cursor or Token: reconnect must not accept stale completions.
}

EFI_STATUS
BkyCdcClassRequest (BKY_CDC_STATE *State, CONST USB_DEVICE_REQUEST *Request,
                    CONST UINT8 *OutData, UINTN OutSize, UINT8 *Reply, UINTN *ReplySize)
{
  UINTN Index;
  UINTN Capacity;
  if (State == NULL || Request == NULL || ReplySize == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  Capacity = *ReplySize;
  *ReplySize = 0;
  if (!State->Configured || Request->Index != 0) {
    return EFI_UNSUPPORTED;
  }
  switch (Request->Request) {
    case 0x20: // SET_LINE_CODING, complete OUT data stage only.
      if (Request->RequestType != 0x21 || Request->Value != 0 ||
          Request->Length != 7 || OutData == NULL || OutSize != 7) {
        return EFI_UNSUPPORTED;
      }
      if (OutData[4] > 2 || OutData[5] > 4 ||
          !((OutData[6] >= 5 && OutData[6] <= 8) || OutData[6] == 16)) {
        return EFI_UNSUPPORTED;
      }
      for (Index = 0; Index < 7; Index++) {
        State->LineCoding[Index] = OutData[Index];
      }
      return EFI_SUCCESS;
    case 0x21: // GET_LINE_CODING; USB allows a shorter host-requested length.
      if (Request->RequestType != 0xA1 || Request->Value != 0 ||
          OutSize != 0 || Reply == NULL) {
        return EFI_UNSUPPORTED;
      }
      *ReplySize = (Request->Length < 7) ? Request->Length : 7;
      if (Capacity < *ReplySize) {
        return EFI_BUFFER_TOO_SMALL;
      }
      for (Index = 0; Index < *ReplySize; Index++) {
        Reply[Index] = State->LineCoding[Index];
      }
      return EFI_SUCCESS;
    case 0x22: // SET_CONTROL_LINE_STATE, DTR/RTS only.
      if (Request->RequestType != 0x21 || Request->Length != 0 ||
          (Request->Value & ~3U) != 0 || OutSize != 0) {
        return EFI_UNSUPPORTED;
      }
      State->ControlLines = Request->Value;
      return EFI_SUCCESS;
    default:
      return EFI_UNSUPPORTED;
  }
}

EFI_STATUS
BkyCdcPrepareTx (BKY_CDC_STATE *State, CONST BKY_LOG_RING *Ring, UINTN RegionSize,
                 UINT8 *Buffer, UINTN *Size, UINT64 *Token)
{
  UINTN Count;
  if (State == NULL || Buffer == NULL || Size == NULL || Token == NULL ||
      !BkyLogValid (Ring, RegionSize)) {
    return EFI_INVALID_PARAMETER;
  }
  if (!State->Configured || (State->ControlLines & 1) == 0 || State->Pending) {
    return EFI_NOT_READY;
  }
  if (State->Token == ~(UINT64)0) {
    return EFI_OUT_OF_RESOURCES;
  }
  State->PendingCursor = State->Cursor;
  Count = BkyLogPeek (Ring, RegionSize, &State->PendingCursor,
                      &State->PendingLost, Buffer, *Size);
  *Size = Count;
  if (Count == 0) {
    return EFI_NOT_READY;
  }
  State->PendingSize = Count;
  State->Pending = TRUE;
  State->Token++;
  *Token = State->Token;
  return EFI_SUCCESS;
}

EFI_STATUS
BkyCdcCompleteTx (BKY_CDC_STATE *State, UINT64 Token, BOOLEAN Success, UINTN Sent)
{
  if (State == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (!State->Pending || State->Token != Token) {
    return EFI_NOT_FOUND;
  }
  if (Sent > State->PendingSize) {
    return EFI_INVALID_PARAMETER;
  }
  State->Pending = FALSE;
  // Failed/zero-byte sends leave the committed cursor and loss counter intact.
  if (Success && Sent != 0) {
    State->Cursor = State->PendingCursor + Sent;
    State->Lost += State->PendingLost;
  }
  return EFI_SUCCESS;
}

UINTN
BkyCdcConfigDescriptor (BOOLEAN HighSpeed, BOOLEAN OtherSpeed, UINT8 *Buffer, UINTN Size)
{
  // CDC ACM: control interface 0, interrupt IN 0x81; data 1, bulk 0x02/0x82.
  // Capabilities 0x02 advertise line coding/control state, not SEND_BREAK.
  CONST UINT8 Descriptor[] = {
    9,2,75,0,2,1,0,0x80,50,
    8,11,0,2,2,2,1,0,
    9,4,0,0,1,2,2,1,0,
    5,0x24,0,0x10,0x01,
    5,0x24,1,0,1,
    4,0x24,2,2,
    5,0x24,6,0,1,
    7,5,0x81,3,16,0,9,
    9,4,1,0,2,0x0A,0,0,0,
    7,5,0x02,2,0,2,0,
    7,5,0x82,2,0,2,0
  };
  UINTN Index;
  if (Buffer == NULL || Size < sizeof (Descriptor)) {
    return sizeof (Descriptor);
  }
  for (Index = 0; Index < sizeof (Descriptor); Index++) {
    Buffer[Index] = Descriptor[Index];
  }
  Buffer[1] = OtherSpeed ? 7 : 2;
  if (!HighSpeed) {
    Buffer[65] = 64;
    Buffer[66] = 0;
    Buffer[72] = 64;
    Buffer[73] = 0;
  }
  return sizeof (Descriptor);
}

UINTN
BkyCdcSerialStateNotification (CONST BKY_CDC_STATE *State, UINT8 *Buffer, UINTN Size)
{
  CONST UINT8 Header[] = {0xA1, 0x20, 0, 0, 0, 0, 2, 0};
  UINTN Index;
  if (State == NULL) {
    return 0;
  }
  if (Buffer == NULL || Size < 10) {
    return 10;
  }
  for (Index = 0; Index < sizeof (Header); Index++) {
    Buffer[Index] = Header[Index];
  }
  // Virtual DCD/DSR, asserted while the configured host opens the port.
  Buffer[8] = (State->Configured && (State->ControlLines & 1) != 0) ? 3 : 0;
  Buffer[9] = 0;
  return 10;
}
