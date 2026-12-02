// SPDX-License-Identifier: BSD-2-Clause-Patent
// Private console-only 2x rendering adapter. Public GOP/physical scanout remain
// 2800x1840. Applications using native GOP are never told a fake framebuffer.
#include <Library/FrameBufferBltLib.h>
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL *mNativeGop;
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL mConsoleGop;
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE mConsoleMode;
STATIC EFI_GRAPHICS_OUTPUT_MODE_INFORMATION mConsoleInfo;
STATIC FRAME_BUFFER_CONFIGURE *mConsoleBlt;
STATIC VOID *mConsolePixels;
STATIC UINT32 mScaleLine[2800];
STATIC EFI_STATUS EFIAPI
BkyScaleQuery (EFI_GRAPHICS_OUTPUT_PROTOCOL *This, UINT32 Number, UINTN *Size,
 EFI_GRAPHICS_OUTPUT_MODE_INFORMATION **Info)
{
 if (Number != 0 || Size == NULL || Info == NULL) { return EFI_INVALID_PARAMETER; }
 *Info = AllocateCopyPool (sizeof (mConsoleInfo), &mConsoleInfo);
 if (*Info == NULL) { return EFI_OUT_OF_RESOURCES; }
 *Size = sizeof (mConsoleInfo); return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI
BkyScaleBlt (EFI_GRAPHICS_OUTPUT_PROTOCOL *This, EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buffer,
 EFI_GRAPHICS_OUTPUT_BLT_OPERATION Op, UINTN Sx, UINTN Sy, UINTN Dx, UINTN Dy,
 UINTN W, UINTN H, UINTN Delta)
{
 EFI_STATUS Status;
 UINTN X,Y;
 EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Row;
 if (W == 0 || H == 0 || Op >= EfiGraphicsOutputBltOperationMax ||
     (Buffer == NULL && Op != EfiBltVideoToVideo)) { return EFI_INVALID_PARAMETER; }
 if (Op != EfiBltVideoToBltBuffer &&
     (Dx >= 1400 || Dy >= 920 || W > 1400-Dx || H > 920-Dy)) { return EFI_INVALID_PARAMETER; }
 if ((Op == EfiBltVideoToBltBuffer || Op == EfiBltVideoToVideo) &&
     (Sx >= 1400 || Sy >= 920 || W > 1400-Sx || H > 920-Sy)) { return EFI_INVALID_PARAMETER; }
 Status = (EFI_STATUS)FrameBufferBlt (mConsoleBlt,Buffer,Op,Sx,Sy,Dx,Dy,W,H,Delta);
 if (EFI_ERROR (Status) || Op == EfiBltVideoToBltBuffer) { return Status; }
 for (Y=Dy;Y<Dy+H;Y++) {
   Row = (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)mConsolePixels + Y*1400 + Dx;
   for (X=0;X<W;X++) {
     UINT32 Pixel = 0xFF000000U | Row[X].Red | ((UINT32)Row[X].Green<<8) | ((UINT32)Row[X].Blue<<16);
     mScaleLine[2*X] = mScaleLine[2*X+1] = Pixel;
   }
   // Write-only scanout, two physical rows per logical row. The panel mode and
   // public GOP do not change; cached shadow supplies readback/scroll/cursor.
   CopyMem ((UINT32 *)(UINTN)mNativeGop->Mode->FrameBufferBase + (Y*2)*2800+Dx*2,mScaleLine,W*8);
   CopyMem ((UINT32 *)(UINTN)mNativeGop->Mode->FrameBufferBase + (Y*2+1)*2800+Dx*2,mScaleLine,W*8);
 }
 MemoryFence ();
 return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI
BkyScaleSet (EFI_GRAPHICS_OUTPUT_PROTOCOL *This, UINT32 Number)
{
 EFI_GRAPHICS_OUTPUT_BLT_PIXEL Black = {0};
 if (Number != 0) { return EFI_UNSUPPORTED; }
 return BkyScaleBlt (This,&Black,EfiBltVideoFill,0,0,0,0,1400,920,0);
}
STATIC EFI_STATUS
BkyCreateConsoleScale (EFI_GRAPHICS_OUTPUT_PROTOCOL **Gop)
{
 UINTN Size=0;
 EFI_GRAPHICS_OUTPUT_MODE_INFORMATION ShadowInfo;
 RETURN_STATUS Result;
 if (mNativeGop != NULL) { return EFI_ALREADY_STARTED; }
 if ((*Gop)->Mode->Info->HorizontalResolution != 2800 ||
     (*Gop)->Mode->Info->VerticalResolution != 1840 ||
     (*Gop)->Mode->Info->PixelsPerScanLine != 2800 ||
     ((*Gop)->Mode->Info->PixelFormat != PixelRedGreenBlueReserved8BitPerColor &&
      (*Gop)->Mode->Info->PixelFormat != PixelBlueGreenRedReserved8BitPerColor) ||
     (*Gop)->Mode->FrameBufferSize < 2800*1840*4) { return EFI_UNSUPPORTED; }
 ShadowInfo = *(*Gop)->Mode->Info;
 ShadowInfo.HorizontalResolution=1400;ShadowInfo.VerticalResolution=920;
 ShadowInfo.PixelsPerScanLine=1400;
 ShadowInfo.PixelFormat=PixelBlueGreenRedReserved8BitPerColor;
 mConsolePixels=AllocateZeroPool (1400*920*4);
 if (mConsolePixels == NULL) { return EFI_OUT_OF_RESOURCES; }
 Result=FrameBufferBltConfigure(mConsolePixels,&ShadowInfo,NULL,&Size);
 if (Result != RETURN_BUFFER_TOO_SMALL) { FreePool(mConsolePixels);mConsolePixels=NULL;return EFI_UNSUPPORTED; }
 mConsoleBlt=AllocatePool(Size);
 if (mConsoleBlt == NULL) { FreePool(mConsolePixels);mConsolePixels=NULL;return EFI_OUT_OF_RESOURCES; }
 Result=FrameBufferBltConfigure(mConsolePixels,&ShadowInfo,mConsoleBlt,&Size);
 if (RETURN_ERROR(Result)) { FreePool(mConsoleBlt);FreePool(mConsolePixels);mConsoleBlt=NULL;mConsolePixels=NULL;return (EFI_STATUS)Result; }
 mConsoleInfo=ShadowInfo;mConsoleInfo.PixelFormat=PixelBltOnly;mConsoleInfo.PixelsPerScanLine=0;
 mConsoleMode.MaxMode=1;mConsoleMode.Info=&mConsoleInfo;mConsoleMode.SizeOfInfo=sizeof(mConsoleInfo);
 mConsoleMode.FrameBufferBase=0;mConsoleMode.FrameBufferSize=0;
 mConsoleGop.QueryMode=BkyScaleQuery;mConsoleGop.SetMode=BkyScaleSet;
 mConsoleGop.Blt=BkyScaleBlt;mConsoleGop.Mode=&mConsoleMode;
 mNativeGop=*Gop;*Gop=&mConsoleGop;
 DEBUG ((DEBUG_WARN,"BKY HIDPI: text 200%%, canvas1400x920, physical/public GOP2800x1840; cached shadow\n"));
 return EFI_SUCCESS;
}
