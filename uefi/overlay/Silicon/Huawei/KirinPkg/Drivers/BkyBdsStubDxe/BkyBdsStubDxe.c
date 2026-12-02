// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <Protocol/Bds.h>
#include <Protocol/DxeSmmReadyToLock.h>
#include <Library/UefiLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/SimpleTextOut.h>
#include <Library/UefiBootManagerLib.h>
#include <Protocol/FirmwareVolume2.h>
#include <Protocol/LoadedImage.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Protocol/WatchdogTimer.h>
#include <Library/DebugLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/TimerLib.h>
#include <Library/PrintLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>

// One second relative period in 100 ns units (unchanged).
#define BKY_BDS_STUB_TICK_PERIOD  10000000ULL

#include "BkyPlatformTrace.h"
#include "BkyApWatchdog.h"
#include "BkyUfsSnapshot.h"
#include "BkyUfsNop.h"
#include "BkyUfsBlockIo.h"
#include "BkyBootModeProbe.h"
#include "BkyUfsBootPolicy.h"
STATIC BOOLEAN mBkyBluetoothReady;
STATIC BOOLEAN mBkyWifiReady;
STATIC BOOLEAN mBkyWifiDmaReady;
STATIC EFI_PHYSICAL_ADDRESS mBkyWifiDmaPool;
#include "BkyAcpi.h"
#include "BkyOsMemory.h"
#include "BkyTouchProbe.h"
#include "BkyRadioProbe.h"
#include "BkyRadioBoard.h"
#include "BkySmbios.h"
#include "BkyBatteryProbe.h"

STATIC EFI_BDS_ARCH_PROTOCOL mBdsStub;
STATIC EFI_HANDLE mBdsImage;
STATIC BOOLEAN mShellOptionRegistered;
STATIC EFI_WATCHDOG_TIMER_ARCH_PROTOCOL *mWatchdog;

#include "BkyWindowsBoot.h"

STATIC VOID
BkyLogSoftwareWatchdog (VOID)
{
  EFI_STATUS Status;
  UINT64 Period = 0;
  if (mWatchdog == NULL) {
    Status = gBS->LocateProtocol (&gEfiWatchdogTimerArchProtocolGuid, NULL, (VOID **)&mWatchdog);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_WARN, "BKY BDS software-watchdog unavailable: %r\n", Status));
      return;
    }
  }
  Status = mWatchdog->GetTimerPeriod (mWatchdog, &Period);
  DEBUG ((DEBUG_WARN, "BKY BDS software-watchdog: status=%r period_100ns=%Lu tick=%Lu\n",
    Status, Period, GetPerformanceCounter ()));
  // Query only: never SetTimerPeriod, RegisterHandler, feed or disable.
}

// charlotte watchdog0 DT + soc_hi_watchdog_v500_interface.h read-only offsets.
// Never read kick/clear/unlock aliases, and never enable a gated peripheral.
STATIC VOID
BkyLogHardwareWatchdog (VOID)
{
  CONST UINTN Base = 0xFF4E1000;
  UINT32 Enable, IntrLoad, ResetLoad, Count, IntrMask, ResetMask, Raw, Pending;
  DEBUG ((DEBUG_WARN, "BKY APWDT sample begin: tick=%Lu base=%lx\n",
    GetPerformanceCounter (), (UINT64)Base));
#define WDT_READ(Name, Offset) do { \
  DEBUG ((DEBUG_WARN, "BKY APWDT read begin: offset=%03x\n", Offset)); \
  Name = MmioRead32 (Base + Offset); \
  DEBUG ((DEBUG_WARN, "BKY APWDT read end: offset=%03x value=%08x\n", Offset, Name)); \
} while (0)
  WDT_READ (Enable, 0x014);
  WDT_READ (IntrLoad, 0x00C);
  WDT_READ (ResetLoad, 0x010);
  WDT_READ (Count, 0x030);
  WDT_READ (IntrMask, 0x020);
  WDT_READ (ResetMask, 0x024);
  WDT_READ (Raw, 0x028);
  WDT_READ (Pending, 0x02C);
#undef WDT_READ
  DEBUG ((DEBUG_WARN, "BKY APWDT state: tick=%Lu en=%08x intr_load=%08x reset_load=%08x count=%08x intr_mask=%08x reset_mask=%08x raw=%08x pending=%08x\n",
    GetPerformanceCounter (), Enable, IntrLoad, ResetLoad, Count,
    IntrMask, ResetMask, Raw, Pending));
}

// First Shell milestone retains the inherited hardware timeout: use ver/exit promptly.
// No unconditional timer feed inside StartImage; BDS resumes ownership on return.
STATIC VOID
BkyLaunchShell (VOID)
{
  EFI_GUID ShellGuid = {0x7c04a583,0x9e3e,0x4f1c,{0xad,0x65,0xe0,0x52,0x68,0xd0,0xb4,0xd1}};
  EFI_HANDLE *Handles = NULL, Child = NULL;
  EFI_FIRMWARE_VOLUME2_PROTOCOL *Fv;
  EFI_LOADED_IMAGE_PROTOCOL *Loaded;
  EFI_DEVICE_PATH_PROTOCOL *Path;
  MEDIA_FW_VOL_FILEPATH_DEVICE_PATH File;
  VOID *Buffer;
  UINTN Count = 0, Index, Size;
  UINT32 Authentication;
  EFI_STATUS Status;
  CHAR16 Options[] = L"-nostartup -nointerrupt -nomap";
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiFirmwareVolume2ProtocolGuid, NULL, &Count, &Handles);
  DEBUG ((DEBUG_WARN, "BKY SHELL FV handles: status=%r count=%Lu\n", Status, (UINT64)Count));
  if (EFI_ERROR (Status)) { return; }
  for (Index = 0; Index < Count; Index++) {
    Status = gBS->HandleProtocol (Handles[Index], &gEfiFirmwareVolume2ProtocolGuid, (VOID **)&Fv);
    if (EFI_ERROR (Status)) { continue; }
    Buffer = NULL; Size = 0;
    Status = Fv->ReadSection (Fv, &ShellGuid, EFI_SECTION_PE32, 0, &Buffer, &Size, &Authentication);
    if (EFI_ERROR (Status)) { continue; }
    File.Header.Type = MEDIA_DEVICE_PATH;
    File.Header.SubType = MEDIA_PIWG_FW_FILE_DP;
    SetDevicePathNodeLength (&File.Header, sizeof (File));
    CopyGuid (&File.FvFileName, &ShellGuid);
    Path = AppendDevicePathNode (DevicePathFromHandle (Handles[Index]), &File.Header);
    if (Path == NULL) { FreePool (Buffer); break; }
    DEBUG ((DEBUG_WARN, "BKY SHELL LoadImage begin: bytes=%Lu authentication=%08x\n", (UINT64)Size, Authentication));
    Status = gBS->LoadImage (FALSE, mBdsImage, Path, Buffer, Size, &Child);
    FreePool (Path); FreePool (Buffer);
    DEBUG ((DEBUG_WARN, "BKY SHELL LoadImage end: status=%r\n", Status));
    if (EFI_ERROR (Status)) { break; }
    Status = gBS->HandleProtocol (Child, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
    if (!EFI_ERROR (Status)) {
      Loaded->LoadOptions = Options;
      Loaded->LoadOptionsSize = sizeof (Options);
      Status = BkyServiceInheritedApWatchdog ();
      DEBUG ((DEBUG_WARN, "BKY SHELL StartImage begin: service=%r; use ver then exit promptly\n", Status));
      if (!EFI_ERROR (Status)) {
        Status = gBS->StartImage (Child, NULL, NULL);
        Child = NULL; // DXE Core unloads EFI applications on return.
        DEBUG ((DEBUG_WARN, "BKY SHELL StartImage returned: status=%r\n", Status));
        BkyServiceInheritedApWatchdog ();
      }
    }
    // An application may already be unloaded by the core on return.
    if (Child != NULL) { gBS->UnloadImage (Child); }
    break;
  }
  FreePool (Handles);
}

// Launch the project's original BootManagerMenuApp, not a custom status page.
STATIC VOID
BkyLaunchMenu (VOID)
{
  EFI_GUID ShellGuid = {0xeec25bdc,0x67f2,0x4d95,{0xb1,0xd5,0xf8,0x1b,0x20,0x39,0xd1,0x1d}};
  EFI_HANDLE *Handles = NULL, Child = NULL;
  EFI_FIRMWARE_VOLUME2_PROTOCOL *Fv;
  EFI_LOADED_IMAGE_PROTOCOL *Loaded;
  EFI_DEVICE_PATH_PROTOCOL *Path;
  MEDIA_FW_VOL_FILEPATH_DEVICE_PATH File;
  VOID *Buffer;
  UINTN Count = 0, Index, Size;
  UINT32 Authentication;
  EFI_STATUS Status;
  CHAR16 Options[] = L"-nostartup -nointerrupt -nomap";
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiFirmwareVolume2ProtocolGuid, NULL, &Count, &Handles);
  DEBUG ((DEBUG_WARN, "BKY NATIVE MENU FV handles: status=%r count=%Lu\n", Status, (UINT64)Count));
  if (EFI_ERROR (Status)) { return; }
  for (Index = 0; Index < Count; Index++) {
    Status = gBS->HandleProtocol (Handles[Index], &gEfiFirmwareVolume2ProtocolGuid, (VOID **)&Fv);
    if (EFI_ERROR (Status)) { continue; }
    Buffer = NULL; Size = 0;
    Status = Fv->ReadSection (Fv, &ShellGuid, EFI_SECTION_PE32, 0, &Buffer, &Size, &Authentication);
    if (EFI_ERROR (Status)) { continue; }
    File.Header.Type = MEDIA_DEVICE_PATH;
    File.Header.SubType = MEDIA_PIWG_FW_FILE_DP;
    SetDevicePathNodeLength (&File.Header, sizeof (File));
    CopyGuid (&File.FvFileName, &ShellGuid);
    Path = AppendDevicePathNode (DevicePathFromHandle (Handles[Index]), &File.Header);
    if (Path == NULL) { FreePool (Buffer); break; }
    if (!mShellOptionRegistered) {
      EFI_BOOT_MANAGER_LOAD_OPTION Option;
      EFI_GUID Guid = {0x7c04a583,0x9e3e,0x4f1c,{0xad,0x65,0xe0,0x52,0x68,0xd0,0xb4,0xd1}};
      EFI_DEVICE_PATH_PROTOCOL *ShellPath;
      CopyGuid (&File.FvFileName, &Guid);
      ShellPath = AppendDevicePathNode (DevicePathFromHandle (Handles[Index]), &File.Header);
      if (ShellPath != NULL) {
        Status = EfiBootManagerInitializeLoadOption (&Option, LoadOptionNumberUnassigned,
          LoadOptionTypeBoot, LOAD_OPTION_ACTIVE, L"UEFI Shell", ShellPath, (UINT8 *)Options, sizeof (Options));
        if (!EFI_ERROR (Status)) {
          Status = EfiBootManagerAddLoadOptionVariable (&Option, MAX_UINTN);
          if (!EFI_ERROR (Status)) { mShellOptionRegistered = TRUE; }
          EfiBootManagerFreeLoadOption (&Option);
        }
        FreePool (ShellPath);
        DEBUG ((DEBUG_WARN, "BKY native menu Shell boot option: %r (emulated variables)\n", Status));
      }
    }
    DEBUG ((DEBUG_WARN, "BKY NATIVE MENU LoadImage begin: bytes=%Lu authentication=%08x\n", (UINT64)Size, Authentication));
    Status = gBS->LoadImage (FALSE, mBdsImage, Path, Buffer, Size, &Child);
    FreePool (Path); FreePool (Buffer);
    DEBUG ((DEBUG_WARN, "BKY NATIVE MENU LoadImage end: status=%r\n", Status));
    if (EFI_ERROR (Status)) { break; }
    Status = gBS->HandleProtocol (Child, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
    if (!EFI_ERROR (Status)) {
      Loaded->LoadOptions = Options;
      Loaded->LoadOptionsSize = sizeof (Options);
      Status = BkyServiceInheritedApWatchdog ();
      DEBUG ((DEBUG_WARN, "BKY NATIVE MENU StartImage begin: service=%r; cooperative console watchdog ownership\n", Status));
      if (!EFI_ERROR (Status)) {
        Status = gBS->StartImage (Child, NULL, NULL);
        Child = NULL; // DXE Core unloads EFI applications on return.
        DEBUG ((DEBUG_WARN, "BKY NATIVE MENU StartImage returned: status=%r\n", Status));
        BkyServiceInheritedApWatchdog ();
      }
    }
    // An application may already be unloaded by the core on return.
    if (Child != NULL) { gBS->UnloadImage (Child); }
    break;
  }
  FreePool (Handles);
}

// Consume through the standard EFI protocol at application TPL, never in USB callbacks.
STATIC VOID
BkyConsoleStep (VOID)
{
  EFI_INPUT_KEY Key;
  UINTN Count;
  if (gST->ConIn == NULL || gST->ConOut == NULL) { return; }
  for (Count = 0; Count < 64; Count++) {
    if (EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) { break; }
    DEBUG ((DEBUG_WARN, "BKY EFI key: scan=%u unicode=%04x\n", Key.ScanCode, Key.UnicodeChar));
    if (Key.ScanCode == SCAN_ESC) {
      gST->ConOut->OutputString (gST->ConOut, L"\r\nBKY EFI console: diagnostic mode\r\n");
    } else if (Key.UnicodeChar == L'h') {
      gST->ConOut->OutputString (gST->ConOut, L"\r\nBKY UEFI bring-up console\r\nh Help | v Version | s Status | m Native Menu | l Shell | Ctrl-] Diagnostics\r\nStandard graphics console; storage and Windows platform support pending.\r\n");
    } else if (Key.UnicodeChar == L'v') {
      gST->ConOut->OutputString (gST->ConOut, L"\r\nBKY EFI version: diag-v46-kdnet Mu-Silicium\r\n");
    } else if (Key.UnicodeChar == L'm') {
      BkyLaunchMenu ();
    } else if (Key.UnicodeChar == L'l') {
      BkyLaunchShell ();
    } else if (Key.UnicodeChar == L's') {
      gST->ConOut->OutputString (gST->ConOut, L"\r\nBKY EFI status: standard input/output, BDS event loop active\r\n");
    }
  }
}

// Bind the standard GraphicsConsole driver to the validated board GOP.
// Mirror text output to the existing RAM/CDC serial console without copying
// the graphics protocol (its methods rely on the original container pointer).
STATIC EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *mSerialOut;
STATIC EFI_TEXT_STRING mGraphicsOutputString;
STATIC EFI_STATUS EFIAPI
BkyMirrorString (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, CHAR16 *String)
{
  EFI_STATUS Status = mGraphicsOutputString (This, String);
  if (mSerialOut != NULL) { mSerialOut->OutputString (mSerialOut, String); }
  return Status;
}
STATIC EFI_STATUS
BkyConnectGraphicsConsole (VOID)
{
  EFI_HANDLE *Handles = NULL;
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *Output;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *PublicGop;
  EFI_STATUS GopStatus;
  UINTN Count = 0, Index;
  EFI_STATUS Status = gBS->LocateHandleBuffer (ByProtocol,
    &gEfiGraphicsOutputProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) { return Status; }
  Status = EFI_NOT_FOUND;
  for (Index = 0; Index < Count; Index++) {
    GopStatus = gBS->HandleProtocol (Handles[Index],
      &gEfiGraphicsOutputProtocolGuid, (VOID **)&PublicGop);
    if (!EFI_ERROR (GopStatus) && PublicGop->Mode != NULL && PublicGop->Mode->Info != NULL) {
      DEBUG ((DEBUG_WARN, "BKY enumerated GOP: index=%Lu handle=%p mode=%u max=%u format=%u width=%u height=%u stride=%u fb=%Lx bytes=%Lu masks=%08x/%08x/%08x/%08x blt=%p\n",
        (UINT64)Index, Handles[Index], PublicGop->Mode->Mode, PublicGop->Mode->MaxMode,
        PublicGop->Mode->Info->PixelFormat, PublicGop->Mode->Info->HorizontalResolution,
        PublicGop->Mode->Info->VerticalResolution, PublicGop->Mode->Info->PixelsPerScanLine,
        PublicGop->Mode->FrameBufferBase, (UINT64)PublicGop->Mode->FrameBufferSize,
        PublicGop->Mode->Info->PixelInformation.RedMask, PublicGop->Mode->Info->PixelInformation.GreenMask,
        PublicGop->Mode->Info->PixelInformation.BlueMask, PublicGop->Mode->Info->PixelInformation.ReservedMask,
        PublicGop->Blt));
    } else {
      DEBUG ((DEBUG_WARN, "BKY enumerated GOP: index=%Lu handle=%p status=%r\n", (UINT64)Index, Handles[Index], GopStatus));
    }
    Status = gBS->ConnectController (Handles[Index], NULL, NULL, TRUE);
    DEBUG ((DEBUG_WARN, "BKY graphics ConnectController: %r\n", Status));
    Status = gBS->HandleProtocol (Handles[Index], &gEfiSimpleTextOutProtocolGuid, (VOID **)&Output);
    if (EFI_ERROR (Status)) { continue; }
    mSerialOut = gST->ConOut;
    mGraphicsOutputString = Output->OutputString;
    Output->OutputString = BkyMirrorString;
    gST->ConOut = gST->StdErr = Output;
    gST->ConsoleOutHandle = gST->StandardErrorHandle = Handles[Index];
    GopStatus = gBS->HandleProtocol (gST->ConsoleOutHandle,
      &gEfiGraphicsOutputProtocolGuid, (VOID **)&PublicGop);
    DEBUG ((DEBUG_WARN, "BKY Windows console GOP: handle=%p status=%r\n", gST->ConsoleOutHandle, GopStatus));
    if (!EFI_ERROR (GopStatus) && PublicGop->Mode != NULL && PublicGop->Mode->Info != NULL) {
      DEBUG ((DEBUG_WARN, "BKY Windows console GOP: mode=%u max=%u info-size=%Lu format=%u width=%u height=%u stride=%u fb=%Lx bytes=%Lu masks=%08x/%08x/%08x/%08x blt=%p\n",
        PublicGop->Mode->Mode, PublicGop->Mode->MaxMode, (UINT64)PublicGop->Mode->SizeOfInfo,
        PublicGop->Mode->Info->PixelFormat, PublicGop->Mode->Info->HorizontalResolution,
        PublicGop->Mode->Info->VerticalResolution, PublicGop->Mode->Info->PixelsPerScanLine,
        PublicGop->Mode->FrameBufferBase, (UINT64)PublicGop->Mode->FrameBufferSize,
        PublicGop->Mode->Info->PixelInformation.RedMask, PublicGop->Mode->Info->PixelInformation.GreenMask,
        PublicGop->Mode->Info->PixelInformation.BlueMask, PublicGop->Mode->Info->PixelInformation.ReservedMask,
        PublicGop->Blt));
    }
    gST->Hdr.CRC32 = 0;
    gBS->CalculateCrc32 (&gST->Hdr, gST->Hdr.HeaderSize, &gST->Hdr.CRC32);
    // GraphicsConsole binding already initialized the output. Avoid a second
    // Reset/SetMode/full-screen clear before launching the native menu.
    DEBUG ((DEBUG_WARN, "BKY standard graphics console connected: modes=%d\n", Output->Mode->MaxMode));
    break;
  }
  FreePool (Handles);
  return Status;
}

// WaitForEvent drives the DXE core event loop so timer callbacks (including
// the CDC transport) keep firing. No boot services are torn down here.
STATIC
VOID
EFIAPI
BkyBdsEntry (
  IN EFI_BDS_ARCH_PROTOCOL *This
  )
{
  EFI_EVENT Tick;
  UINTN     Index;
  UINTN     Iteration = 0;
  EFI_STATUS Status;
  EFI_STATUS GraphicsStatus;
  EFI_STATUS ReadyStatus;
  UINT64 CounterStart;
  UINT64 CounterEnd;
  UINT64 CounterFrequency;

  Tick = NULL;
  CounterFrequency = GetPerformanceCounterProperties (&CounterStart, &CounterEnd);
  DEBUG ((DEBUG_WARN, "BKY BDS counter: frequency=%Lu start=%Lu end=%Lu\n",
    CounterFrequency, CounterStart, CounterEnd));
  BkyLogSoftwareWatchdog ();
  BkyLogHardwareWatchdog ();
  Status = BkyServiceInheritedApWatchdog ();
  DEBUG ((DEBUG_WARN, "BKY APWDT initial service: status=%r\n", Status));
  DEBUG ((DEBUG_WARN, "BKY BDS enter: tick=%Lu\n", GetPerformanceCounter ()));
  Status = gBS->CreateEvent (EVT_TIMER, TPL_CALLBACK, NULL, NULL, &Tick);
  DEBUG ((DEBUG_WARN, "BKY BDS CreateEvent: status=%r\n", Status));
  if (EFI_ERROR (Status)) {
    CpuDeadLoop ();
    return;
  }

  BkyUfsSnapshot ();
  if (BkyUfsNopProbe () && BkyUfsReadProbe ()) { BkyInstallReadOnlyDisk (); }
  BkyBootModeProbe ();
  BkyPrepareBootUfsPolicy ();
  BkyTouchProbe ();
  BkyTouchTransportProbe ();
  BkyRadioProbe ();
  BkyRadioApbProbe ();
  BkyRadioFnpllProbe ();
  BkyRadioKphyProbe ();
  BkyRadioBoardProbe ();
  BkyBatteryProbe ();
  if (mBkyBluetoothReady) { BkyRadioLinkProbe (); }
#if BKY_ENABLE_BCPU_WIFI_OPEN
  BkyRadioWifiNotifyOpen ();
#endif
  BkyInstallAcpi ();
  Status = BkyInstallSmbios ();
  DEBUG ((DEBUG_WARN, "BKY SMBIOS installation: %r\n", Status));
  BkyPublishOsMemory ();
  GraphicsStatus = BkyConnectGraphicsConsole ();
  DEBUG ((DEBUG_WARN, "BKY graphics console setup: %r; Windows boot continues without console when unsupported\n", GraphicsStatus));
  // Complete the PI firmware trust boundary before loading external images,
  // even when no text console can bind to this GOP mode.
  EFI_HANDLE LockHandle = NULL;
  EfiEventGroupSignal (&gEfiEndOfDxeEventGroupGuid);
  DEBUG ((DEBUG_WARN, "BKY BDS EndOfDxe callbacks completed\n"));
  ReadyStatus = gBS->InstallProtocolInterface (&LockHandle,
    &gEfiDxeSmmReadyToLockProtocolGuid, EFI_NATIVE_INTERFACE, NULL);
  DEBUG ((DEBUG_WARN, "BKY BDS ReadyToLock: %r\n", ReadyStatus));
  if (!EFI_ERROR (ReadyStatus)) { BkyLaunchWindowsPe (); }
  if (!EFI_ERROR (GraphicsStatus) && !EFI_ERROR (ReadyStatus)) { BkyLaunchMenu (); }
  DEBUG ((DEBUG_WARN, "BKY BDS stub: event loop start\n"));

  for ( ; ; ) {
    if ((Iteration < 5) || ((Iteration % 5 == 0) && (Iteration <= 180)) ||
        ((Iteration % 30 == 0) && (Iteration > 180) && (Iteration <= 1800))) {
      DEBUG ((DEBUG_WARN, "BKY BDS heartbeat begin: tick=%Lu iteration=%Lu\n",
        GetPerformanceCounter (), (UINT64)Iteration));
    }
    Status = gBS->SetTimer (Tick, TimerRelative, BKY_BDS_STUB_TICK_PERIOD);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "BKY BDS SetTimer failed: %r\n", Status));
      CpuDeadLoop ();
      return;
    }
    Status = gBS->WaitForEvent (1, &Tick, &Index);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "BKY BDS WaitForEvent failed: %r\n", Status));
      CpuDeadLoop ();
      return;
    }
    if ((Iteration < 5) || ((Iteration % 5 == 0) && (Iteration <= 180)) ||
        ((Iteration % 30 == 0) && (Iteration > 180) && (Iteration <= 1800))) {
      DEBUG ((DEBUG_WARN, "BKY BDS heartbeat end: tick=%Lu iteration=%Lu\n",
        GetPerformanceCounter (), (UINT64)Iteration));
      BkyLogSoftwareWatchdog ();
      if ((Iteration % 10 == 0) && (Iteration <= 180)) {
        BkyLogHardwareWatchdog ();
      }
    }
    // Feed only after successful event-loop progress; a hung loop still resets.
    if ((Iteration % 5) == 0) {
      Status = BkyServiceInheritedApWatchdog ();
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "BKY APWDT service failed: %r\n", Status));
      }
    }
    BkyConsoleStep ();
    Iteration++;
  }
}

EFI_STATUS
EFIAPI
BkyBdsStubDxeEntry (
  IN EFI_HANDLE       ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_STATUS Status;
  EFI_HANDLE Handle;

  mBdsImage = ImageHandle;
  mBdsStub.Entry = BkyBdsEntry;

  Handle = NULL;
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Handle,
                  &gEfiBdsArchProtocolGuid,
                  &mBdsStub,
                  NULL
                  );
  ASSERT_EFI_ERROR (Status);

  return Status;
}
