// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <Protocol/UsbFunctionIo.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextOut.h>
#include <Protocol/DevicePath.h>
#include <Guid/EventGroup.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BaseLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>
#include <Library/DebugLib.h>
#include "../BkyBdsStubDxe/BkyApWatchdog.h"
#include <Library/BkyUsbControlLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/ResetSystemLib.h>

#include "BkyConsoleInput.h"
#include "BkyButtons.h"
STATIC BKY_CONSOLE_INPUT mInput;
STATIC UINT64 mInputCommands;
STATIC BOOLEAN mKeyMode = TRUE;
STATIC UINT8 mEscapeState;
STATIC UINT64 mEscapeSince;
STATIC UINT64 mLastInputService;

// Cooperative ownership: feed only when a live application queries input,
// including WaitForKey notifications. No autonomous timer feeds a stuck app.
STATIC VOID
BkyInputProgress (VOID)
{
  UINT64 Now = GetTimeInNanoSecond (GetPerformanceCounter ());
  if (Now - mLastInputService >= 5000000000ULL) {
    mLastInputService = Now;
    BkyServiceInheritedApWatchdog ();
  }
}

STATIC UINT8 mKeys[128];
STATIC UINTN mKeyHead, mKeyCount;
STATIC BOOLEAN mLastCr;
STATIC UINT64 mKeyDropped;
STATIC EFI_SIMPLE_TEXT_INPUT_PROTOCOL mTextInput;
STATIC EFI_HANDLE mConsoleHandle;
STATIC struct {
  VENDOR_DEVICE_PATH Vendor;
  EFI_DEVICE_PATH_PROTOCOL End;
} mConsolePath = {
  {{HARDWARE_DEVICE_PATH, HW_VENDOR_DP, {sizeof (VENDOR_DEVICE_PATH), 0}},
   {0x86bca2e5,0x3637,0x4f03,{0xa8,0x92,0xa3,0x59,0xfe,0x20,0x7d,0xf5}}},
  {END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, {4, 0}}
};

STATIC VOID
BkyClearKeys (VOID)
{
  mKeyHead = mKeyCount = 0;
  mLastCr = FALSE;
  mEscapeState = 0;
}

STATIC EFI_STATUS EFIAPI
BkyTextReset (EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, BOOLEAN Extended)
{
  EFI_TPL Old = gBS->RaiseTPL (TPL_NOTIFY);
  BkyClearKeys ();
  gBS->RestoreTPL (Old);
  return EFI_SUCCESS;
}

STATIC VOID
BkyMergeButtons (VOID)
{
  UINT8 Byte = BkyPollButtons ();
  EFI_TPL Old;
  if (Byte == 0) { return; }
  Old = gBS->RaiseTPL (TPL_NOTIFY);
  if (mKeyCount < sizeof (mKeys)) { mKeys[(mKeyHead + mKeyCount++) % sizeof (mKeys)] = Byte; }
  else { mKeyDropped++; }
  gBS->RestoreTPL (Old);
}

STATIC EFI_STATUS EFIAPI
BkyReadKey (EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, EFI_INPUT_KEY *Key)
{
  EFI_TPL Old;
  UINT8 Byte;
  if (Key == NULL) { return EFI_INVALID_PARAMETER; }
  BkyInputProgress ();
  BkyMergeButtons ();
  Old = gBS->RaiseTPL (TPL_NOTIFY);
  if (mKeyCount == 0) { gBS->RestoreTPL (Old); return EFI_NOT_READY; }
  Byte = mKeys[mKeyHead];
  mKeyHead = (mKeyHead + 1) % sizeof (mKeys);
  mKeyCount--;
  gBS->RestoreTPL (Old);
  Key->ScanCode = Byte == 27 ? SCAN_ESC :
    (Byte >= 0x80 && Byte <= 0x83 ? (UINT16)(SCAN_UP + Byte - 0x80) : SCAN_NULL);
  Key->UnicodeChar = Key->ScanCode != SCAN_NULL ? 0 : Byte;
  return EFI_SUCCESS;
}

STATIC VOID EFIAPI
BkyWaitKey (EFI_EVENT Event, VOID *Context)
{
  BkyInputProgress ();
  BkyMergeButtons ();
  if (mEscapeState == 1 && GetTimeInNanoSecond (GetPerformanceCounter ()) - mEscapeSince >= 100000000ULL) {
    // An isolated ESC is delivered when the consumer next waits. For arrows,
    // send the complete VT100 sequence together over CDC.
    if (mKeyCount < sizeof (mKeys)) {
      mKeys[(mKeyHead + mKeyCount++) % sizeof (mKeys)] = 27;
    }
    mEscapeState = 0;
  }
  if (mKeyCount != 0) { gBS->SignalEvent (Event); }
}

// Called only by the serialized USB callback at TPL_CALLBACK.
STATIC VOID
BkyQueueKey (UINT8 Byte)
{
  // Ctrl-] explicitly returns to diagnostic commands; ESC belongs to UEFI.
  if (Byte == 29) { mKeyMode = FALSE; mEscapeState = 0; return; }
  if (mEscapeState == 1 && Byte == '[') { mEscapeState = 2; return; }
  if (mEscapeState == 2) {
    mEscapeState = 0;
    switch (Byte) {
      case 'A': Byte = 0x80; break;
      case 'B': Byte = 0x81; break;
      case 'C': Byte = 0x82; break;
      case 'D': Byte = 0x83; break;
      default: return;
    }
  } else if (Byte == 27) { mEscapeState = 1; mEscapeSince = GetTimeInNanoSecond (GetPerformanceCounter ()); return; }
  else { mEscapeState = 0; }
  if (Byte == '\n' && mLastCr) { mLastCr = FALSE; return; }
  mLastCr = Byte == '\r';
  if (Byte == '\n') { Byte = '\r'; }
  if (Byte == 127) { Byte = 8; }
  if (Byte != 27 && Byte != 8 && Byte != '\r' && (Byte < 32 || Byte > 0x83 || (Byte > 126 && Byte < 0x80))) { return; }
  if (mKeyCount == sizeof (mKeys)) { mKeyDropped++; return; }
  mKeys[(mKeyHead + mKeyCount) % sizeof (mKeys)] = Byte;
  mKeyCount++;

}

typedef enum { Idle, OutData, InData, StatusStage } CONTROL_PHASE;
STATIC EFI_USBFN_IO_PROTOCOL *mUsb;
STATIC UINT32 mTraceBudget = 128;
STATIC UINT64 mPollCount;
#define CDC_TRACE(Args) do { if (mTraceBudget != 0) { mTraceBudget--; DEBUG (Args); } } while (0)
STATIC BKY_CDC_STATE mCdc;
STATIC BKY_USB_IDENTITY mIdentity;
STATIC BKY_LOG_RING *mRing;
STATIC UINTN mRingSize;
STATIC EFI_EVENT mTimer;
STATIC EFI_EVENT mExit;
STATIC VOID *mBuffers[4]; // EP0, bulk TX, bulk RX, notification; all DMA allocations.
STATIC BOOLEAN mRunning;
STATIC BOOLEAN mHighSpeed = TRUE;
STATIC BOOLEAN mRxPending;
STATIC BOOLEAN mNotifyPending;
STATIC BOOLEAN mNotifyDirty;
STATIC UINT64 mTxToken;
STATIC CONTROL_PHASE mPhase;
STATIC USB_DEVICE_REQUEST mRequest;
STATIC UINT8 mConfiguration;
STATIC UINT8 mRawConfig[75];
STATIC EFI_USB_DEVICE_DESCRIPTOR mDevice;
STATIC EFI_USB_INTERFACE_INFO mInterface[2];
STATIC EFI_USB_INTERFACE_INFO *mInterfaces[2];
STATIC EFI_USB_ENDPOINT_DESCRIPTOR *mControlEndpoints[1];
STATIC EFI_USB_ENDPOINT_DESCRIPTOR *mDataEndpoints[2];
STATIC EFI_USB_CONFIG_INFO mConfig;
STATIC EFI_USB_CONFIG_INFO *mConfigs[1];
STATIC EFI_USB_DEVICE_INFO mDeviceInfo;

STATIC
VOID
Stall (VOID)
{
  BOOLEAN State = TRUE;
  mPhase = Idle;
  mConfiguration = 0xFF;
  mUsb->SetEndpointStallState (mUsb, 0, EfiUsbEndpointDirectionDeviceTx, &State);
}

STATIC
EFI_STATUS
Submit (UINT8 Ep, BOOLEAN In, UINTN Size, VOID *Buffer)
{
  EFI_STATUS Result;
  CDC_TRACE ((DEBUG_WARN, "BKY CDC submit begin: ep=%u in=%u size=%Lu\n", Ep, In, (UINT64)Size));
  Result = mUsb->Transfer (mUsb, Ep,
    In ? EfiUsbEndpointDirectionDeviceTx : EfiUsbEndpointDirectionDeviceRx,
    &Size, Buffer);
  CDC_TRACE ((DEBUG_WARN, "BKY CDC submit end: ep=%u in=%u status=%r\n", Ep, In, Result));
  return Result;
}

STATIC
VOID
ApproveStatus (VOID)
{
  BOOLEAN In = (mRequest.Length == 0 || (mRequest.RequestType & 0x80) == 0);
  mPhase = StatusStage;
  if (EFI_ERROR (Submit (0, In, 0, mBuffers[0]))) {
    Stall ();
  }
}

STATIC
VOID
Setup (CONST USB_DEVICE_REQUEST *Request)
{
  EFI_STATUS Result;
  UINTN Size = 256;
  CDC_TRACE ((DEBUG_WARN, "BKY CDC setup: type=%02x req=%02x value=%04x index=%04x len=%u\n",
    Request->RequestType, Request->Request, Request->Value, Request->Index, Request->Length));
  CopyMem (&mRequest, Request, sizeof (mRequest));
  mPhase = Idle;
  mConfiguration = 0xFF;
  if ((Request->RequestType & 0x60) == 0x20) {
    if (Request->RequestType == 0x21 && Request->Request == 0x20 &&
        Request->Length == 7 && Request->Index == 0 && Request->Value == 0 &&
        mCdc.Configured) {
      mPhase = OutData;
      if (EFI_ERROR (Submit (0, FALSE, 7, mBuffers[0]))) {
        Stall ();
      }
      return;
    }
    Result = BkyCdcClassRequest (&mCdc, Request, NULL, 0, mBuffers[0], &Size);
    if (!EFI_ERROR (Result) && Request->Request == 0x22) {
      mNotifyDirty = TRUE;
    }
  } else {
    Result = BkyUsbStandardRequest (&mIdentity, &mCdc, mHighSpeed,
      Request, mBuffers[0], &Size, &mConfiguration);
  }
  if (EFI_ERROR (Result)) {
    Stall ();
  } else if ((Request->RequestType & 0x80) != 0 && Request->Length != 0) {
    mPhase = InData;
    if (EFI_ERROR (Submit (0, TRUE, Size, mBuffers[0]))) {
      Stall ();
    }
  } else {
    ApproveStatus ();
  }
}

STATIC VOID
BkyConsoleReceive (UINTN Size)
{
  UINTN Index;
  UINTN Responses = 0;
  BKY_INPUT_COMMAND Command;
  for (Index = 0; Index < Size; Index++) {
    if (mKeyMode) {
      BkyQueueKey (((UINT8 *)mBuffers[2])[Index]);
      continue;
    }
    Command = BkyInputByte (&mInput, ((UINT8 *)mBuffers[2])[Index]);
    if (Command == BkyInputNone) { continue; }
    // Bound response amplification per 512-byte RX completion.
    if (Responses++ >= 4) { continue; }
    mInputCommands++;
    switch (Command) {
      case BkyInputHelp:
        DEBUG ((DEBUG_WARN, "BKY CONSOLE help: help version status ping console reboot\n"));
        break;
      case BkyInputVersion:
        DEBUG ((DEBUG_WARN, "BKY CONSOLE version: diag-v46-kdnet Mu-Silicium BKY\n"));
        break;
      case BkyInputStatus:
        DEBUG ((DEBUG_WARN, "BKY CONSOLE status: polls=%Lu configured=%u lines=%04x cursor=%Lu written=%Lu lost=%Lu commands=%Lu\n",
          mPollCount, mCdc.Configured, mCdc.ControlLines, mCdc.Cursor,
          mRing->Written, mCdc.Lost, mInputCommands));
        break;
      case BkyInputConsole:
        BkyClearKeys ();
        mKeyMode = TRUE;
        DEBUG ((DEBUG_WARN, "BKY EFI console active: h=help v=version s=status Ctrl-]=diagnostics\n"));
        break;
      case BkyInputPing:
        DEBUG ((DEBUG_WARN, "BKY CONSOLE pong: commands=%Lu\n", mInputCommands));
        break;
      case BkyInputReboot:
        DEBUG ((DEBUG_WARN, "BKY CONSOLE reboot: PSCI cold reset requested; no partition writes\n"));
        ResetCold ();
        DEBUG ((DEBUG_ERROR, "BKY CONSOLE reboot: PSCI reset returned unsupported\n"));
        break;
      case BkyInputRejected:
        DEBUG ((DEBUG_WARN, "BKY CONSOLE rejected: invalid or oversized line\n"));
        break;
      default:
        DEBUG ((DEBUG_WARN, "BKY CONSOLE unknown: use help\n"));
        break;
    }
  }
}

STATIC
VOID
TransferDone (CONST EFI_USBFN_TRANSFER_RESULT *Transfer)
{
  EFI_STATUS Result;
  UINTN Size;
  CDC_TRACE ((DEBUG_WARN, "BKY CDC done: ep=%u dir=%u status=%u bytes=%Lu phase=%u configured=%u lines=%04x\n",
    Transfer->EndpointIndex, Transfer->Direction, Transfer->TransferStatus,
    (UINT64)Transfer->BytesTransferred, (UINT32)mPhase, mCdc.Configured, mCdc.ControlLines));
  if (Transfer->EndpointIndex == 0) {
    if (Transfer->TransferStatus != UsbTransferStatusComplete) {
      mPhase = Idle;
      mConfiguration = 0xFF;
      return;
    }
    if (mPhase == OutData && Transfer->Direction == EfiUsbEndpointDirectionDeviceRx) {
      Size = 256;
      Result = BkyCdcClassRequest (&mCdc, &mRequest, mBuffers[0],
        Transfer->BytesTransferred, mBuffers[0], &Size);
      if (EFI_ERROR (Result)) {
        Stall ();
      } else {
        ApproveStatus ();
      }
    } else if (mPhase == InData && Transfer->Direction == EfiUsbEndpointDirectionDeviceTx) {
      ApproveStatus ();
    } else if (mPhase == StatusStage &&
               Transfer->BytesTransferred == 0 &&
               Transfer->Direction == ((mRequest.Length == 0 ||
                 (mRequest.RequestType & 0x80) == 0) ?
                 EfiUsbEndpointDirectionDeviceTx : EfiUsbEndpointDirectionDeviceRx)) {
      if (mConfiguration != 0xFF) {
        BkyCdcSetConfigured (&mCdc, mConfiguration == 1);
        mNotifyDirty = TRUE;
      }
      mPhase = Idle;
    }
  } else if (Transfer->EndpointIndex == 2) {
    if (Transfer->Direction == EfiUsbEndpointDirectionDeviceTx) {
      BkyCdcCompleteTx (&mCdc, mTxToken,
        Transfer->TransferStatus == UsbTransferStatusComplete, Transfer->BytesTransferred);
    } else {
      if (mRxPending && mCdc.Configured &&
          Transfer->TransferStatus == UsbTransferStatusComplete &&
          Transfer->BytesTransferred <= 512) {
        BkyConsoleReceive (Transfer->BytesTransferred);
      } else {
        // Never retain partial input after an invalid transfer.
        BkyClearKeys ();
        mInput.Used = 0;
        mInput.Discard = FALSE;
      }
      mRxPending = FALSE;
    }
  } else if (Transfer->EndpointIndex == 1 &&
             Transfer->Direction == EfiUsbEndpointDirectionDeviceTx &&
             mNotifyPending) {
    mNotifyPending = FALSE;
    if (Transfer->TransferStatus != UsbTransferStatusComplete ||
        Transfer->BytesTransferred != 10) {
      mNotifyDirty = TRUE;
    }
  }
}

STATIC
VOID
Service (VOID)
{
  BOOLEAN Interrupts;
  UINTN Size;
  EFI_STATUS Result;
  if (!mCdc.Configured) {
    return;
  }
  if (!mRxPending) {
    Size = mHighSpeed ? 512 : 64;
    if (!EFI_ERROR (Submit (2, FALSE, Size, mBuffers[2]))) {
      mRxPending = TRUE;
    }
  }
  if (mNotifyDirty && !mNotifyPending) {
    Size = BkyCdcSerialStateNotification (&mCdc, mBuffers[3], 16);
    if (!EFI_ERROR (Submit (1, TRUE, Size, mBuffers[3]))) {
      mNotifyDirty = FALSE;
      mNotifyPending = TRUE;
    }
  }
  if (!mCdc.Pending) {
    Size = 512;
    Interrupts = SaveAndDisableInterrupts ();
    Result = BkyCdcPrepareTx (&mCdc, mRing, mRingSize, mBuffers[1], &Size, &mTxToken);
    SetInterruptState (Interrupts);
    if (!EFI_ERROR (Result) && EFI_ERROR (Submit (2, TRUE, Size, mBuffers[1]))) {
      BkyCdcCompleteTx (&mCdc, mTxToken, FALSE, 0);
    }
  }
}

STATIC
VOID EFIAPI
Poll (EFI_EVENT Event, VOID *Context)
{
  EFI_USBFN_MESSAGE Message;
  EFI_USBFN_MESSAGE_PAYLOAD Payload;
  UINTN Size;
  UINTN Count;
  if (!mRunning) {
    return;
  }
  mPollCount++;
  if ((mPollCount == 1) || (mPollCount == 100) || (mPollCount == 1000) ||
      (mPollCount == 5000) || (mPollCount == 30000)) {
    DEBUG ((DEBUG_WARN, "BKY CDC poll: count=%Lu configured=%u lines=%04x phase=%u pending=%u cursor=%Lu written=%Lu lost=%Lu\n",
      mPollCount, mCdc.Configured, mCdc.ControlLines, (UINT32)mPhase,
      mCdc.Pending, mCdc.Cursor, mRing->Written, mCdc.Lost));
  }
  for (Count = 0; Count < 32; Count++) {
    Size = sizeof (Payload);
    if (EFI_ERROR (mUsb->EventHandler (mUsb, &Message, &Size, &Payload)) ||
        Message == EfiUsbMsgNone) {
      break;
    }
    CDC_TRACE ((DEBUG_WARN, "BKY CDC event: message=%u\n", Message));
    switch (Message) {
      case EfiUsbMsgSetupPacket:
        Setup ((CONST USB_DEVICE_REQUEST *)&Payload.udr);
        break;
      case EfiUsbMsgEndpointStatusChangedRx:
      case EfiUsbMsgEndpointStatusChangedTx:
        TransferDone (&Payload.utr);
        break;
      case EfiUsbMsgBusEventReset:
      case EfiUsbMsgBusEventDetach:
        BkyCdcSetConfigured (&mCdc, FALSE);
        BkyClearKeys ();
        mKeyMode = TRUE;
        mRxPending = mNotifyPending = FALSE;
        mInput.Used = 0;
        mInput.Discard = FALSE;
        mPhase = Idle;
        mConfiguration = 0xFF;
        break;
      case EfiUsbMsgBusEventSpeed:
        mHighSpeed = Payload.ubs == UsbBusSpeedHigh;
        break;
      default:
        break;
    }
  }
  Service ();
}

STATIC
VOID EFIAPI
ExitBoot (EFI_EVENT Event, VOID *Context)
{
  UINT64 Start;
  UINTN Attempts;
  if (!mRunning) { return; }
  if (mTimer != NULL) {
    gBS->SetTimer (mTimer, TimerCancel, 0);
  }
  // The TPL_NOTIFY OS handoff callback has already recorded its checkpoints.
  // Drain preallocated CDC buffers before stopping USB; no allocations, no
  // debugger wait, and no watchdog feeding. Always stop if the host is absent.
  DEBUG ((DEBUG_WARN, "BKY CDC ExitBootServices entered: bounded final log drain\n"));
  Start = GetPerformanceCounter ();
  for (Attempts = 0; Attempts < 256 && mCdc.Configured &&
       (mCdc.ControlLines & 1) != 0 &&
       (mCdc.Pending || mCdc.Cursor < mRing->Written); Attempts++) {
    Poll (NULL, NULL);
    if (GetTimeInNanoSecond (GetPerformanceCounter () - Start) >= 100000000ULL) { break; }
    MicroSecondDelay (200);
  }
  DEBUG ((DEBUG_WARN, "BKY CDC ExitBootServices drain end: attempts=%Lu cursor=%Lu written=%Lu pending=%u\n",
    (UINT64)Attempts, mCdc.Cursor, mRing->Written, mCdc.Pending));
  mRunning = FALSE;
  {
    EFI_STATUS Status=mUsb->StopController(mUsb);
    DEBUG((DEBUG_WARN,"BKY CDC ExitBootServices stop: %r; DMA memory reserved\n",Status));
  }
}

EFI_STATUS EFIAPI
BkyCdcEntry (EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS Result;
  UINTN Index;
  UINTN Size;
  UINT16 Packet;
  EFI_HANDLE *Outputs = NULL;
  UINTN OutputCount;
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *Output;
  EFI_STATUS StopResult;
  USB_DEVICE_REQUEST Request = {0x80,6,0x0100,0,18};

  // Reserved RAM must be initialized by SEC; never initialize or guess it here.
  mRing = (BKY_LOG_RING *)(UINTN)FixedPcdGet64 (PcdBkyLogBase);
  mRingSize = FixedPcdGet32 (PcdBkyLogSize);
  if (mRing == NULL || !BkyLogValid (mRing, mRingSize)) {
    return EFI_NOT_READY;
  }
  Result = gBS->LocateProtocol (&gEfiUsbFunctionIoProtocolGuid, NULL, (VOID **)&mUsb);
  if (EFI_ERROR (Result)) {
    return Result;
  }
  Result = mUsb->GetEndpointMaxPacketSize (mUsb, UsbEndpointBulk, UsbBusSpeedUnknown, &Packet);
  if (EFI_ERROR (Result) || Packet != 512) {
    return EFI_UNSUPPORTED; // Requires the BKY USB2 controller configuration.
  }
  Result = mUsb->GetVendorIdProductId (mUsb, &mIdentity.VendorId, &mIdentity.ProductId);
  if (EFI_ERROR (Result)) {
    return Result;
  }
  BkyCdcInitialize (&mCdc);
  Size = sizeof (mDevice);
  Result = BkyUsbStandardRequest (&mIdentity, &mCdc, TRUE, &Request,
    (UINT8 *)&mDevice, &Size, &mConfiguration);
  if (EFI_ERROR (Result)) {
    return Result;
  }
  BkyCdcConfigDescriptor (TRUE, FALSE, mRawConfig, sizeof (mRawConfig));
  mControlEndpoints[0] = (EFI_USB_ENDPOINT_DESCRIPTOR *)&mRawConfig[45];
  mDataEndpoints[0] = (EFI_USB_ENDPOINT_DESCRIPTOR *)&mRawConfig[61];
  mDataEndpoints[1] = (EFI_USB_ENDPOINT_DESCRIPTOR *)&mRawConfig[68];
  mInterface[0].InterfaceDescriptor = (EFI_USB_INTERFACE_DESCRIPTOR *)&mRawConfig[17];
  mInterface[0].EndpointDescriptorTable = mControlEndpoints;
  mInterface[1].InterfaceDescriptor = (EFI_USB_INTERFACE_DESCRIPTOR *)&mRawConfig[52];
  mInterface[1].EndpointDescriptorTable = mDataEndpoints;
  mInterfaces[0] = &mInterface[0];
  mInterfaces[1] = &mInterface[1];
  mConfig.ConfigDescriptor = (EFI_USB_CONFIG_DESCRIPTOR *)mRawConfig;
  mConfig.InterfaceInfoTable = mInterfaces;
  mConfigs[0] = &mConfig;
  mDeviceInfo.DeviceDescriptor = &mDevice;
  mDeviceInfo.ConfigInfoTable = mConfigs;
  DEBUG ((DEBUG_WARN, "BKY CDC: StartController begin\n"));
  Result = mUsb->StartController (mUsb);
  DEBUG ((DEBUG_WARN, "BKY CDC: StartController result=%r\n", Result));
  if (EFI_ERROR (Result)) {
    return Result;
  }
  for (Index = 0; Index < 4; Index++) {
    Result = mUsb->AllocateTransferBuffer (mUsb, 512, &mBuffers[Index]);
    if (EFI_ERROR (Result)) {
      goto Failed;
    }
  }
  Result = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ExitBoot, NULL,
    &gEfiEventExitBootServicesGuid, &mExit);
  if (EFI_ERROR (Result)) {
    goto Failed;
  }
  Result = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, Poll, NULL, &mTimer);
  if (EFI_ERROR (Result)) {
    goto Failed;
  }
  DEBUG ((DEBUG_WARN, "BKY CDC: ConfigureEnableEndpoints begin\n"));
  Result = mUsb->ConfigureEnableEndpoints (mUsb, &mDeviceInfo);
  DEBUG ((DEBUG_WARN, "BKY CDC: ConfigureEnableEndpoints result=%r\n", Result));
  if (EFI_ERROR (Result)) {
    goto Failed;
  }
  mRunning = TRUE;
  Result = gBS->SetTimer (mTimer, TimerPeriodic, 100000); // 10 ms, bounded work.
  if (!EFI_ERROR (Result)) {
    mTextInput.Reset = BkyTextReset;
    mTextInput.ReadKeyStroke = BkyReadKey;
    Result = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, BkyWaitKey, NULL, &mTextInput.WaitForKey);
    if (EFI_ERROR (Result)) { goto Failed; }
    Result = gBS->InstallMultipleProtocolInterfaces (&mConsoleHandle,
      &gEfiSimpleTextInProtocolGuid, &mTextInput,
      &gEfiDevicePathProtocolGuid, &mConsolePath, NULL);
    if (EFI_ERROR (Result)) {
      gBS->CloseEvent (mTextInput.WaitForKey);
      mTextInput.WaitForKey = NULL;
      goto Failed;
    }
    // The prior serial console remains our output provider. Replace only input.
    SystemTable->ConIn = &mTextInput;
    SystemTable->ConsoleInHandle = mConsoleHandle;
    Result = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleTextOutProtocolGuid, NULL, &OutputCount, &Outputs);
    if (!EFI_ERROR (Result)) {
      for (Index = 0; Index < OutputCount; Index++) {
        if (!EFI_ERROR (gBS->HandleProtocol (Outputs[Index], &gEfiSimpleTextOutProtocolGuid, (VOID **)&Output)) &&
            Output == SystemTable->ConOut) {
          SystemTable->ConsoleOutHandle = Outputs[Index];
          SystemTable->StandardErrorHandle = Outputs[Index];
          SystemTable->StdErr = Output;
          break;
        }
      }
      gBS->FreePool (Outputs);
    }
    SystemTable->Hdr.CRC32 = 0;
    gBS->CalculateCrc32 (SystemTable, SystemTable->Hdr.HeaderSize, &SystemTable->Hdr.CRC32);
    DEBUG ((DEBUG_WARN, "BKY EFI SimpleTextInput installed; use console command\n"));
    return EFI_SUCCESS;
  }
Failed:
  DEBUG ((DEBUG_ERROR, "BKY CDC: initialization failed=%r; stopping controller\n", Result));
  mRunning = FALSE;
  StopResult = mUsb->StopController (mUsb); // Never free buffers while DMA may be active.
  DEBUG ((DEBUG_WARN, "BKY CDC: cleanup StopController=%r original=%r\n", StopResult, Result));
  if (mTimer != NULL) {
    gBS->CloseEvent (mTimer);
    mTimer = NULL;
  }
  if (mExit != NULL) {
    gBS->CloseEvent (mExit);
    mExit = NULL;
  }
  if (EFI_ERROR (StopResult)) {
    return StopResult; // Retain DMA allocations if stopping the controller failed.
  }
  for (Index = 0; Index < 4; Index++) {
    if (mBuffers[Index] != NULL) {
      mUsb->FreeTransferBuffer (mUsb, mBuffers[Index]);
      mBuffers[Index] = NULL;
    }
  }
  return Result;
}
