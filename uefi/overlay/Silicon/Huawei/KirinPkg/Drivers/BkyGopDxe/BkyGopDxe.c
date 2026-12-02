// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/DevicePath.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/DebugLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/FrameBufferBltLib.h>
#include <BkyDisplayHandoff.h>
#include <Library/BootGraphicsLib.h>
#include <Library/TimerLib.h>
STATIC FRAME_BUFFER_CONFIGURE *mBlt;
// Public GOP exposes BGRX plus the real linear framebuffer to winload.
// Physical packing follows the SEC handoff: inherited RGBA or v55 requested
// BGRX with matching DM readback. Readback is not an active scanout ACK.
STATIC UINTN mScanoutBase;
STATIC BOOLEAN mNativeBgrx;
STATIC UINTN mScanoutReservationPages;
STATIC UINT32 mOpaqueLine[2800];
STATIC UINT32 mLargeBltTrace = 32;
STATIC UINT32 mModeTrace = 32;
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL mGop;
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE mMode;
STATIC EFI_GRAPHICS_OUTPUT_MODE_INFORMATION mInfo;
#pragma pack (1)
STATIC struct {
  ACPI_EXTENDED_HID_DEVICE_PATH Acpi;
  CHAR8 HidString[8];
  CHAR8 UidString[1];
  CHAR8 CidString[1];
  EFI_DEVICE_PATH_PROTOCOL End;
} mPath = {
  // Expanded ACPI node: a nonempty HID string supersedes numeric HID=0;
  // empty UID string selects numeric UID=0, matching \\_SB.DISP in DSDT.
  {{ACPI_DEVICE_PATH, ACPI_EXTENDED_DP,
    {sizeof (ACPI_EXTENDED_HID_DEVICE_PATH) + 10, 0}}, 0, 0, 0},
  "BKY0001", "", "",
  {END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE,{4,0}}
};
#pragma pack ()
STATIC_ASSERT (sizeof (mPath) == 30,
               "BKY expanded ACPI path must be 26 bytes plus End");
STATIC EFI_STATUS EFIAPI
Query (EFI_GRAPHICS_OUTPUT_PROTOCOL *This, UINT32 Number, UINTN *Size,
       EFI_GRAPHICS_OUTPUT_MODE_INFORMATION **Info)
{
  if (mModeTrace != 0) {
    mModeTrace--;
    DEBUG ((DEBUG_WARN, "BKY GOP QueryMode: this=%p number=%u size=%p info=%p\n", This, Number, Size, Info));
  }
  if (This == NULL || Size == NULL || Info == NULL || Number != 0) { return EFI_INVALID_PARAMETER; }
  *Info = AllocateCopyPool (sizeof (mInfo), &mInfo);
  if (*Info == NULL) { return EFI_OUT_OF_RESOURCES; }
  *Size = sizeof (mInfo);
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI
Blt (EFI_GRAPHICS_OUTPUT_PROTOCOL *This, EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buffer,
     EFI_GRAPHICS_OUTPUT_BLT_OPERATION Op, UINTN Sx, UINTN Sy, UINTN Dx,
     UINTN Dy, UINTN W, UINTN H, UINTN Delta)
{
  RETURN_STATUS Status;
  UINTN X,Y, Bytes;
  UINT64 Start = 0;
  BOOLEAN Trace;
  UINT32 Color;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Source;
  volatile UINT32 *Pixel;
  if (This == NULL || mBlt == NULL || W == 0 || H == 0 || Op >= EfiGraphicsOutputBltOperationMax) {
    return EFI_INVALID_PARAMETER;
  }
  if (Op != EfiBltVideoToVideo && Buffer == NULL) { return EFI_INVALID_PARAMETER; }
  if (Op != EfiBltVideoToBltBuffer &&
      (Dx >= mInfo.HorizontalResolution || Dy >= mInfo.VerticalResolution ||
       W > mInfo.HorizontalResolution - Dx || H > mInfo.VerticalResolution - Dy)) { return EFI_INVALID_PARAMETER; }
  Trace = W * H >= 1000000 && mLargeBltTrace != 0;
  if (Trace) { mLargeBltTrace--; Start = GetPerformanceCounter (); }
  // Pack into the selected physical layout in cached RAM before scanout writes.
  // Inherited RGBA requires opaque alpha; requested BGRX also writes X=FF here.
  // The separate raw probe deliberately compares X=FF against X=00.
  if (Op == EfiBltVideoFill) {
    Color = 0xFF000000U | (mNativeBgrx ? Buffer->Blue : Buffer->Red) | ((UINT32)Buffer->Green << 8) | ((UINT32)(mNativeBgrx ? Buffer->Red : Buffer->Blue) << 16);
    for (Y = Dy; Y < Dy + H; Y++) {
      UINT32 *Destination = (UINT32 *)mScanoutBase + Y * mInfo.PixelsPerScanLine + Dx;
      Bytes = W * 4;
      if (((UINTN)Destination & 7) != 0) { *Destination++ = Color; Bytes -= 4; }
      if (Bytes >= 8) {
        SetMem64 (Destination, Bytes & ~(UINTN)7, ((UINT64)Color << 32) | Color);
        Destination += (Bytes & ~(UINTN)7) / 4;
      }
      if ((Bytes & 4) != 0) { *Destination = Color; }
    }
  } else if (Op == EfiBltBufferToVideo) {
    if (W > ARRAY_SIZE (mOpaqueLine) || Sx > MAX_UINTN / 4 - W || Sy > MAX_UINTN - H) { return EFI_INVALID_PARAMETER; }
    if (Delta == 0) { Delta = W * 4; }
    if (Delta < (Sx + W) * 4 || Sy + H - 1 > (MAX_UINTN - (Sx + W) * 4) / Delta) { return EFI_INVALID_PARAMETER; }
    for (Y = 0; Y < H; Y++) {
      Source = (VOID *)((UINT8 *)Buffer + (Sy + Y) * Delta + Sx * 4);
      for (X = 0; X < W; X++) {
        mOpaqueLine[X] = 0xFF000000U | (mNativeBgrx ? Source[X].Blue : Source[X].Red) | ((UINT32)Source[X].Green << 8) | ((UINT32)(mNativeBgrx ? Source[X].Red : Source[X].Blue) << 16);
      }
      CopyMem ((UINT32 *)mScanoutBase + (Dy + Y) * mInfo.PixelsPerScanLine + Dx, mOpaqueLine, W * 4);
    }
  } else {
    Status = FrameBufferBlt (mBlt, Buffer, Op, Sx, Sy, Dx, Dy, W, H, Delta);
    if (RETURN_ERROR (Status)) { return (EFI_STATUS)Status; }
    // Video-to-video sources may predate UEFI's first opaque write.
    if (Op == EfiBltVideoToVideo) {
      for (Y = Dy; Y < Dy + H; Y++) {
        Pixel = (volatile UINT32 *)mScanoutBase + Y * mInfo.PixelsPerScanLine + Dx;
        for (X = 0; X < W; X++) { Pixel[X] |= 0xFF000000; }
      }
    }
  }
  if (Op != EfiBltVideoToBltBuffer) { MemoryFence (); }
  if (Trace) {
    DEBUG ((DEBUG_WARN,"BKY GOP performance: op=%u width=%Lu height=%Lu elapsed_us=%Lu tick=%Lu\n",
      (UINT32)Op,(UINT64)W,(UINT64)H,GetTimeInNanoSecond (GetPerformanceCounter ()-Start)/1000,GetPerformanceCounter ()));
  }
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI
Set (EFI_GRAPHICS_OUTPUT_PROTOCOL *This, UINT32 Number)
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Black = {0,0,0,0xFF};
  if (mModeTrace != 0) {
    mModeTrace--;
    DEBUG ((DEBUG_WARN, "BKY GOP SetMode: this=%p number=%u\n", This, Number));
  }
  if (This == NULL || Number != 0) { return EFI_UNSUPPORTED; }
  return Blt (This, &Black, EfiBltVideoFill, 0,0,0,0,mInfo.HorizontalResolution,mInfo.VerticalResolution,0);
}

STATIC EFI_STATUS
BkyReserveScanout (UINT64 Base, UINT64 Size)
{
  EFI_PHYSICAL_ADDRESS Address;
  EFI_MEMORY_DESCRIPTOR *Map;
  EFI_MEMORY_DESCRIPTOR *Descriptor;
  UINTN Pages;
  UINTN RuntimeAlignmentPages;
  UINTN MapSize;
  UINTN MapKey;
  UINTN DescriptorSize;
  UINTN Offset;
  UINT32 DescriptorVersion;
  UINT64 ReservedBytes;
  UINT64 ConventionalBytes;
  EFI_STATUS Status;

  // Kirin's inherited framebuffer lives in normal DDR. Keep it out of the
  // EFI conventional-memory pool so Winload and the kernel cannot zero or
  // reuse the live DPU scanout while BasicDisplay maps it.
  if (Base == 0 || Size == 0 || Base > MAX_UINTN || Size > MAX_UINTN ||
      Size > MAX_UINT64 - Base ||
      (Base & (0x10000 - 1)) != 0) {
    return EFI_INVALID_PARAMETER;
  }

  Pages = EFI_SIZE_TO_PAGES ((UINTN)Size);
  RuntimeAlignmentPages = EFI_SIZE_TO_PAGES (0x10000);
  Pages = ALIGN_VALUE (Pages, RuntimeAlignmentPages);

  // The inherited framebuffer aperture may already be EfiReservedMemoryType
  // in the platform map. AllocatePages cannot retype reserved GCD memory, so
  // accept it when the full scanout is already protected.
  MapSize = 0;
  Status = gBS->GetMemoryMap (&MapSize, NULL, &MapKey, &DescriptorSize, &DescriptorVersion);
  if (Status != EFI_BUFFER_TOO_SMALL || DescriptorSize < sizeof (*Map)) {
    return EFI_ERROR (Status) ? Status : EFI_COMPROMISED_DATA;
  }
  MapSize += 8 * DescriptorSize;
  Map = AllocatePool (MapSize);
  if (Map == NULL) { return EFI_OUT_OF_RESOURCES; }
  Status = gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescriptorSize, &DescriptorVersion);
  if (EFI_ERROR (Status) || DescriptorSize < sizeof (*Map) || DescriptorSize == 0) {
    FreePool (Map);
    return EFI_ERROR (Status) ? Status : EFI_COMPROMISED_DATA;
  }

  ReservedBytes = 0;
  ConventionalBytes = 0;
  for (Offset = 0; Offset + DescriptorSize <= MapSize; Offset += DescriptorSize) {
    UINT64 Low;
    UINT64 High;
    Descriptor = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Offset);
    if (Descriptor->NumberOfPages > (MAX_UINT64 - Descriptor->PhysicalStart) / EFI_PAGE_SIZE) {
      continue;
    }
    Low = MAX (Base, Descriptor->PhysicalStart);
    High = MIN (Base + Size, Descriptor->PhysicalStart + EFI_PAGES_TO_SIZE (Descriptor->NumberOfPages));
    if (High <= Low) { continue; }
    if (Descriptor->Type == EfiReservedMemoryType || Descriptor->Type == EfiACPIMemoryNVS) {
      ReservedBytes += High - Low;
    } else if (Descriptor->Type == EfiConventionalMemory) {
      ConventionalBytes += High - Low;
    }
  }
  FreePool (Map);

  if (ReservedBytes >= Size) {
    mScanoutReservationPages = Pages;
    DEBUG ((DEBUG_WARN, "BKY GOP: inherited scanout reservation base=%Lx bytes=%Lu pages=%Lu\n",
      Base, Size, (UINT64)Pages));
    return EFI_SUCCESS;
  }
  if (ConventionalBytes < Size) {
    return EFI_NOT_FOUND;
  }

  Address = Base;
  Status = gBS->AllocatePages (AllocateAddress, EfiACPIMemoryNVS, Pages, &Address);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "BKY GOP: scanout reservation failed base=%Lx pages=%Lu status=%r\n",
      Base, (UINT64)Pages, Status));
    return Status;
  }
  if (Address != Base) {
    DEBUG ((DEBUG_ERROR, "BKY GOP: scanout reservation returned unexpected base=%Lx expected=%Lx\n",
      Address, Base));
    return EFI_DEVICE_ERROR;
  }

  mScanoutReservationPages = Pages;
  DEBUG ((DEBUG_WARN, "BKY GOP: scanout reserved base=%Lx bytes=%Lu pages=%Lu type=ACPI-NVS\n",
    Base, Size, (UINT64)Pages));
  return EFI_SUCCESS;
}

EFI_STATUS EFIAPI
BkyGopEntry (EFI_HANDLE Image, EFI_SYSTEM_TABLE *SystemTable)
{
  BKY_DISPLAY_HANDOFF *H = (VOID *)(UINTN)(FixedPcdGet64 (PcdBkyEntryEvidenceBase)+BKY_DISPLAY_RECORD_OFFSET);
  EFI_HANDLE Handle=NULL;
  EFI_STATUS Status;
  UINTN Size=0;
  RETURN_STATUS Result;
  if (H->Magic!=BKY_DISPLAY_MAGIC || H->Version!=1 || H->Base!=0x34380000 ||
      H->Width!=2800 || H->Height!=1840 || H->Stride!=11200 || (H->DmaFormat!=0xD && H->DmaFormat!=5) || H->Size!=20608000) {
    DEBUG ((DEBUG_ERROR,"BKY GOP: no matching inherited display descriptor; no drawing\n"));
    return EFI_UNSUPPORTED;
  }
  mNativeBgrx = H->DmaFormat == 5;
  DEBUG ((DEBUG_WARN, "BKY GOP v55: native BGRX=%u (DM readback only, NOT active ACK)\n", mNativeBgrx));
  mInfo.Version=0;mInfo.HorizontalResolution=H->Width;mInfo.VerticalResolution=H->Height;
  // The audited ARM64 winload accepts public BGRX (1) and a direct linear
  // framebuffer handoff. Private storage remains inherited RGBA on fallback;
  // DmaFormat=5 selects v55 requested/readback BGRX, still requiring optical
  // verification of actual display consumption. Public layout is always BGRX.
  mInfo.PixelFormat=PixelBlueGreenRedReserved8BitPerColor;mInfo.PixelsPerScanLine=H->Stride/4;
  mScanoutBase=(UINTN)H->Base;
  // FrameBufferBltLib must match the selected private physical packing.
  // Public GOP exposes both Blt and a direct BGRX framebuffer; on inherited
  // RGBA fallback, direct Windows writes retain the known layout mismatch.
  {
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION StorageInfo=mInfo;
    StorageInfo.PixelFormat=mNativeBgrx ? PixelBlueGreenRedReserved8BitPerColor : PixelRedGreenBlueReserved8BitPerColor;
    Result=FrameBufferBltConfigure ((VOID *)mScanoutBase,&StorageInfo,NULL,&Size);
  }
  if (Result!=RETURN_BUFFER_TOO_SMALL) { return (EFI_STATUS)Result; }
  mBlt=AllocatePool(Size);if (mBlt==NULL) { return EFI_OUT_OF_RESOURCES; }
  {
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION StorageInfo=mInfo;
    StorageInfo.PixelFormat=mNativeBgrx ? PixelBlueGreenRedReserved8BitPerColor : PixelRedGreenBlueReserved8BitPerColor;
    Result=FrameBufferBltConfigure ((VOID *)mScanoutBase,&StorageInfo,mBlt,&Size);
  }
  if (RETURN_ERROR(Result)) { FreePool(mBlt);mBlt=NULL;return (EFI_STATUS)Result; }
  Status = BkyReserveScanout (H->Base, H->Size);
  if (EFI_ERROR (Status)) {
    // The inherited panel range may already be represented as firmware-
    // reserved memory, which AllocatePages cannot retype. Do not let that
    // bookkeeping limitation suppress a valid GOP mode or block WinPE.
    DEBUG ((DEBUG_WARN, "BKY GOP: continuing with inherited reserved scanout; OS handoff still needs verification\n"));
  }
  mMode.MaxMode=1;mMode.Mode=0;mMode.Info=&mInfo;mMode.SizeOfInfo=sizeof(mInfo);
  mMode.FrameBufferBase=H->Base;mMode.FrameBufferSize=(UINTN)H->Size;
  mGop.QueryMode=Query;mGop.SetMode=Set;mGop.Blt=Blt;mGop.Mode=&mMode;
  Status=gBS->InstallMultipleProtocolInterfaces (&Handle,&gEfiGraphicsOutputProtocolGuid,&mGop,
    &gEfiDevicePathProtocolGuid,&mPath,NULL);
  if (EFI_ERROR(Status)) { FreePool(mBlt);mBlt=NULL;return Status; }
  DEBUG ((DEBUG_WARN,"BKY GOP: installed 2800x1840 BGRX handoff probe; framebuffer=%Lx bytes=%Lu reservation-pages=%Lu\n",
    (UINT64)mMode.FrameBufferBase,(UINT64)mMode.FrameBufferSize,(UINT64)mScanoutReservationPages));
  Status = DisplayBootGraphic (BG_SYSTEM_LOGO);
  DEBUG ((DEBUG_WARN,"BKY LOGO early: original BootLogo.bmp status=%r\n", Status));
  return EFI_SUCCESS;
}
