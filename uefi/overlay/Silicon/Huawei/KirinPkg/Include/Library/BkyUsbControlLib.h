// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_USB_CONTROL_LIB_H_
#define BKY_USB_CONTROL_LIB_H_
#include <Library/BkyCdcLib.h>

// Transport-independent standard requests. The DXE adapter applies Configuration
// only after a successful status stage; 0xff means no configuration change.
// ReplySize is capacity in, response/required length out. Unsupported requests
// must be stalled, not silently acknowledged by the controller.
typedef struct {
  UINT16 VendorId;
  UINT16 ProductId;
} BKY_USB_IDENTITY;

EFI_STATUS
BkyUsbStandardRequest (
  CONST BKY_USB_IDENTITY *Identity,
  CONST BKY_CDC_STATE *State,
  BOOLEAN HighSpeed,
  CONST USB_DEVICE_REQUEST *Request,
  UINT8 *Reply,
  UINTN *ReplySize,
  UINT8 *Configuration
  );
#endif
