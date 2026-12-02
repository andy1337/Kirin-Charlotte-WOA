/* Public release: replace synthetic identity values with target configuration. */
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Protocol/SimpleFileSystem.h>
#include <Guid/EventGroup.h>
#include "BkyWdtHandoff.h"
#include "BkyWindowsKernel2307.h"
STATIC BKY_WDT_OS_STATE mWindowsWdt;
STATIC EFI_EVENT mWindowsExitEvent;
STATIC VOID EFIAPI BkyWindowsExit(EFI_EVENT Event,VOID *Context)
{
 UINT32 Dbr=MmioRead32(0xFA500058),TaskDbr=MmioRead32(0xFA500078);
 DEBUG((DEBUG_WARN,"BKY WINDOWS ExitBootServices begin: UFS-dbr=%08x task-dbr=%08x WDT-enable=%08x\n",Dbr,TaskDbr,MmioRead32(0xFF4E1014)));
 BkyWindowsKernelHandoff();
 {
   volatile UINT32 *Fb=(volatile UINT32 *)(UINTN)0x34380000;
   UINTN P, Samples=0, NonzeroRgb=0, Nonopaque=0, NonzeroTransparent=0;
   for(P=0;P<2800*1840;P+=1021) {
     UINT32 Pixel=Fb[P];Samples++;
     if((Pixel&0x00FFFFFF)!=0) { NonzeroRgb++; }
     if((Pixel>>24)!=0xFF) { Nonopaque++; }
     if((Pixel&0x00FFFFFF)!=0 && (Pixel>>24)==0) { NonzeroTransparent++; }
   }
   DEBUG((DEBUG_WARN,"BKY WINDOWS framebuffer sample: count=%Lu rgb-nonzero=%Lu alpha-not-ff=%Lu rgb-with-alpha-zero=%Lu; readonly samples, no display repair\n",
     (UINT64)Samples,(UINT64)NonzeroRgb,(UINT64)Nonopaque,(UINT64)NonzeroTransparent));
 }
 // All reads are synchronous. Never reset, clear doorbells or release DMA.
 if(Dbr==0 && TaskDbr==0) {
   MmioWrite32(0xFA500060,0);MmioWrite32(0xFA500080,0);MemoryFence();
 }
 mBkyDiskFaulted=TRUE;
 DEBUG((DEBUG_WARN,"BKY WINDOWS ExitBootServices checkpoint: UFS-run=%08x task-run=%08x WDT=%08x; DMA buffers pinned; no OS success claim\n",
   MmioRead32(0xFA500060),MmioRead32(0xFA500080),MmioRead32(0xFF4E1014)));
}
// Match the installed ESP by its frozen GPT identity as well as its bounds.
// The servicing PE remains a fallback when the installed loader is absent.
STATIC BOOLEAN BkyIsWindowsPath(EFI_DEVICE_PATH_PROTOCOL *Dp,BOOLEAN Installed)
{
 STATIC CONST EFI_GUID EspGuid={0xa1a77f8f,0x7ae3,0x5583,{0x98,0x11,0x21,0x84,0x51,0xa6,0x1c,0x29}};
 UINTN N=0;
 while(!IsDevicePathEnd(Dp) && N++<32) {
   if(DevicePathNodeLength(Dp)<sizeof(EFI_DEVICE_PATH_PROTOCOL)) { return FALSE; }
   if(Dp->Type==MEDIA_DEVICE_PATH && Dp->SubType==MEDIA_HARDDRIVE_DP && DevicePathNodeLength(Dp)==sizeof(HARDDRIVE_DEVICE_PATH)) {
     HARDDRIVE_DEVICE_PATH *Hd=(VOID *)Dp;
     if(Installed) {
       return Hd->PartitionNumber==88 && Hd->PartitionStart==36779520 && Hd->PartitionSize==131072 &&
         Hd->MBRType==MBR_TYPE_EFI_PARTITION_TABLE_HEADER && Hd->SignatureType==SIGNATURE_TYPE_GUID &&
         CompareMem(Hd->Signature,&EspGuid,sizeof(EspGuid))==0;
     }
     return Hd->PartitionNumber==84 && Hd->PartitionStart==326656 && Hd->PartitionSize==2392576;
   }
   Dp=NextDevicePathNode(Dp);
 }
 return FALSE;
}
STATIC BOOLEAN BkyLaunchWindowsPe(VOID)
{
 EFI_HANDLE *Handles=NULL,Child=NULL;UINTN Count=0,I,Pass,ExitSize=0;
 EFI_STATUS Status,Restore;EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
 EFI_FILE_PROTOCOL *Root,*File;EFI_DEVICE_PATH_PROTOCOL *Path;
 CHAR16 *ExitData=NULL;CONST CHAR16 *Loader;
 if(mBkyDiskHandle==NULL || mBkyDiskFaulted) { return FALSE; }
 Status=gBS->LocateHandleBuffer(ByProtocol,&gEfiSimpleFileSystemProtocolGuid,NULL,&Count,&Handles);
 DEBUG((DEBUG_WARN,"BKY WINDOWS filesystems: status=%r count=%Lu\n",Status,(UINT64)Count));
 if(EFI_ERROR(Status)) { return FALSE; }
 for(Pass=0;Pass<2;Pass++) {
 Loader=Pass==0?L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi":L"\\EFI\\BOOT\\BOOTAA64.EFI";
 for(I=0;I<Count;I++) {
   EFI_DEVICE_PATH_PROTOCOL *Dp=DevicePathFromHandle(Handles[I]);
   if(Dp==NULL || DevicePathNodeLength(Dp)<sizeof(VENDOR_DEVICE_PATH) || CompareMem(Dp,&mBkyDiskPath.Vendor,sizeof(VENDOR_DEVICE_PATH))!=0 || !BkyIsWindowsPath(Dp,Pass==0)) { continue; }
   Status=gBS->HandleProtocol(Handles[I],&gEfiSimpleFileSystemProtocolGuid,(VOID **)&Fs);
   if(EFI_ERROR(Status)) { continue; }
   Status=Fs->OpenVolume(Fs,&Root);if(EFI_ERROR(Status)) { continue; }
   Status=Root->Open(Root,&File,(CHAR16 *)Loader,EFI_FILE_MODE_READ,0);
   if(!EFI_ERROR(Status)) { File->Close(File); }
   if(!EFI_ERROR(Status) && Pass==0) {
     Status=Root->Open(Root,&File,L"\\EFI\\Microsoft\\Boot\\BCD",EFI_FILE_MODE_READ,0);
     if(!EFI_ERROR(Status)) { File->Close(File); }
   }
   Root->Close(Root);
   if(EFI_ERROR(Status)) { continue; }
   Path=FileDevicePath(Handles[I],(CHAR16 *)Loader);
   if(Path==NULL) { continue; }
   DEBUG((DEBUG_WARN,"BKY WINDOWS LoadImage begin: target=%a path=%s\n",Pass==0?"installed-Windows-WinESP":"servicing-PE-super",Loader));
   Status=gBS->LoadImage(FALSE,mBdsImage,Path,NULL,0,&Child);FreePool(Path);
   DEBUG((DEBUG_WARN,"BKY WINDOWS LoadImage end: status=%r handle=%p\n",Status,Child));
   if(EFI_ERROR(Status)) { continue; }
   if(mBkyKernelMap==NULL) {
     mBkyKernelMapCapacity=0x10000;
     mBkyKernelMap=AllocatePool(mBkyKernelMapCapacity);
     if(mBkyKernelMap==NULL) { gBS->UnloadImage(Child); break; }
   }
   Status=gBS->CreateEventEx(EVT_NOTIFY_SIGNAL,TPL_NOTIFY,BkyWindowsExit,NULL,&gEfiEventExitBootServicesGuid,&mWindowsExitEvent);
   if(EFI_ERROR(Status)) { gBS->UnloadImage(Child);break; }
   Status=BkyStopWatchdogForOs(&mWindowsWdt);
   DEBUG((DEBUG_WARN,"BKY WINDOWS watchdog handoff: status=%r enable=%08x; no autonomous feed\n",Status,MmioRead32(0xFF4E1014)));
   if(EFI_ERROR(Status)) {
     BkyRestoreWatchdogFromOs(&mWindowsWdt);gBS->CloseEvent(mWindowsExitEvent);gBS->UnloadImage(Child);break;
   }
   gBS->SetWatchdogTimer(0,0,0,NULL);
   EfiSignalEventReadyToBoot();
   DEBUG((DEBUG_WARN,"BKY WINDOWS ReadyToBoot callbacks completed\n"));
   DEBUG((DEBUG_WARN,"BKY WINDOWS StartImage begin: ARM64 boot manager; target=%a\n",Pass==0?"installed-Windows":"servicing-PE"));
   Status=gBS->StartImage(Child,&ExitSize,&ExitData);
   DEBUG((DEBUG_WARN,"BKY WINDOWS StartImage returned: status=%r exit-bytes=%Lu\n",Status,(UINT64)ExitSize));
   Restore=BkyRestoreWatchdogFromOs(&mWindowsWdt);
   DEBUG((DEBUG_WARN,"BKY WINDOWS watchdog restore on return: %r\n",Restore));
   gBS->CloseEvent(mWindowsExitEvent);mWindowsExitEvent=NULL;
   if(ExitData!=NULL) { DEBUG((DEBUG_WARN,"BKY WINDOWS exit data: %.160s\n",ExitData));FreePool(ExitData); }
   gBS->UnloadImage(Child);Child=NULL;ExitData=NULL;ExitSize=0;
   break;
 }
 }
 FreePool(Handles);return FALSE;
}
