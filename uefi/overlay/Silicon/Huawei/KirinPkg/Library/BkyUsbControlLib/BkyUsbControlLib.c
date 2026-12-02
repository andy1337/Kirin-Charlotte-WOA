// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyUsbControlLib.h>

STATIC
EFI_STATUS
CopyResponse (CONST UINT8 *Data, UINTN Size, UINT16 Requested,
              UINT8 *Reply, UINTN Capacity, UINTN *ReplySize)
{
  UINTN Index;
  if (Size > Requested) {
    Size = Requested;
  }
  *ReplySize = Size;
  if (Size > Capacity || (Size != 0 && Reply == NULL)) {
    return EFI_BUFFER_TOO_SMALL;
  }
  for (Index = 0; Index < Size; Index++) {
    Reply[Index] = Data[Index];
  }
  return EFI_SUCCESS;
}

EFI_STATUS
BkyUsbStandardRequest (
  CONST BKY_USB_IDENTITY *Identity,
  CONST BKY_CDC_STATE *State,
  BOOLEAN HighSpeed,
  CONST USB_DEVICE_REQUEST *Request,
  UINT8 *Reply,
  UINTN *ReplySize,
  UINT8 *Configuration
  )
{
  UINT8 Data[128];
  UINTN Size;
  UINTN Capacity;
  UINTN Index;
  CONST CHAR8 *Text;
  UINT8 Descriptor;
  UINT8 DescriptorIndex;

  if (Identity == NULL || State == NULL || Request == NULL ||
      ReplySize == NULL || Configuration == NULL ||
      Identity->VendorId == 0 || Identity->ProductId == 0) {
    return EFI_INVALID_PARAMETER;
  }
  Capacity = *ReplySize;
  *ReplySize = 0;
  *Configuration = 0xFF;

  switch (Request->Request) {
    case 6: // GET_DESCRIPTOR
      if (Request->RequestType != 0x80) {
        return EFI_UNSUPPORTED;
      }
      Descriptor = (UINT8)(Request->Value >> 8);
      DescriptorIndex = (UINT8)Request->Value;
      if (Descriptor != 3 && (DescriptorIndex != 0 || Request->Index != 0)) {
        return EFI_UNSUPPORTED;
      }
      switch (Descriptor) {
        case 1: {
          CONST UINT8 Device[] = {
            18,1,0,2,0xEF,2,1,64,0,0,0,0,0,1,1,2,0,1
          };
          for (Index = 0; Index < sizeof (Device); Index++) {
            Data[Index] = Device[Index];
          }
          // No serial number until a verified unique identity is available.
          Data[8] = (UINT8)Identity->VendorId;
          Data[9] = (UINT8)(Identity->VendorId >> 8);
          Data[10] = (UINT8)Identity->ProductId;
          Data[11] = (UINT8)(Identity->ProductId >> 8);
          Size = sizeof (Device);
          break;
        }
        case 2:
        case 7:
          Size = BkyCdcConfigDescriptor (
            Descriptor == 7 ? !HighSpeed : HighSpeed, Descriptor == 7, Data, sizeof (Data));
          break;
        case 6: {
          CONST UINT8 Qualifier[] = {10,6,0,2,0xEF,2,1,64,1,0};
          for (Index = 0; Index < sizeof (Qualifier); Index++) {
            Data[Index] = Qualifier[Index];
          }
          Size = sizeof (Qualifier);
          break;
        }
        case 3:
          if (DescriptorIndex == 0) {
            if (Request->Index != 0) {
              return EFI_UNSUPPORTED;
            }
            Data[0] = 4;
            Data[1] = 3;
            Data[2] = 9;
            Data[3] = 4;
            Size = 4;
          } else {
            if (Request->Index != 0x0409) {
              return EFI_UNSUPPORTED;
            }
            if (DescriptorIndex == 1) {
              Text = "Mu-Silicium";
            } else if (DescriptorIndex == 2) {
              Text = "BKY UEFI Debug";
            } else {
              return EFI_UNSUPPORTED;
            }
            Size = 2;
            for (Index = 0; Text[Index] != 0 && Size + 2 <= sizeof (Data); Index++) {
              Data[Size++] = (UINT8)Text[Index];
              Data[Size++] = 0;
            }
            Data[0] = (UINT8)Size;
            Data[1] = 3;
          }
          break;
        default:
          return EFI_UNSUPPORTED;
      }
      return CopyResponse (Data, Size, Request->Length, Reply, Capacity, ReplySize);

    case 8: // GET_CONFIGURATION
      if (Request->RequestType != 0x80 || Request->Value != 0 ||
          Request->Index != 0 || Request->Length != 1) {
        return EFI_UNSUPPORTED;
      }
      Data[0] = State->Configured ? 1 : 0;
      return CopyResponse (Data, 1, 1, Reply, Capacity, ReplySize);

    case 9: // SET_CONFIGURATION, deferred until successful status stage.
      if (Request->RequestType != 0 || Request->Value > 1 ||
          Request->Index != 0 || Request->Length != 0) {
        return EFI_UNSUPPORTED;
      }
      *Configuration = (UINT8)Request->Value;
      return EFI_SUCCESS;

    case 0: // GET_STATUS for device or configured interfaces.
      if (Request->Value != 0 || Request->Length != 2 ||
          !((Request->RequestType == 0x80 && Request->Index == 0) ||
            (Request->RequestType == 0x81 && State->Configured && Request->Index < 2))) {
        return EFI_UNSUPPORTED;
      }
      Data[0] = Data[1] = 0; // Bus powered, remote wakeup unsupported.
      return CopyResponse (Data, 2, 2, Reply, Capacity, ReplySize);

    case 10: // GET_INTERFACE
      if (Request->RequestType != 0x81 || !State->Configured ||
          Request->Index > 1 || Request->Value != 0 || Request->Length != 1) {
        return EFI_UNSUPPORTED;
      }
      Data[0] = 0;
      return CopyResponse (Data, 1, 1, Reply, Capacity, ReplySize);

    case 11: // SET_INTERFACE; only alternate zero exists.
      if (Request->RequestType != 1 || !State->Configured ||
          Request->Index > 1 || Request->Value != 0 || Request->Length != 0) {
        return EFI_UNSUPPORTED;
      }
      return EFI_SUCCESS;

    default:
      // SET_ADDRESS belongs to the controller, endpoint features to the adapter.
      return EFI_UNSUPPORTED;
  }
}
