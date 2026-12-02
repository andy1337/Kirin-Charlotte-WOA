// SPDX-License-Identifier: BSD-2-Clause-Patent
// Collect layout before Windows starts. Expose a frozen, read-only ACPI view.
#include <Protocol/SimpleFileSystem.h>
#include "hufs-policy.h"
#include "hufs-policy.c"
STATIC UINT8 *mBkyBootUfsPolicy;
STATIC VOID BkyPrepareBootUfsPolicy(VOID)
{
 EFI_HANDLE *Handles=NULL;
 EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
 EFI_FILE_PROTOCOL *Root=NULL,*File=NULL;
 EFI_PARTITION_INFO_PROTOCOL *Info;
 EFI_DEVICE_PATH_PROTOCOL *Dp;
 EFI_STATUS Status;
 UINTN Count=0,I,Size;
 UINT8 *Config=AllocatePool(4096),*Raw=AllocatePool(6*4096),Extra;
 if(Config==NULL || Raw==NULL || mBkyDiskHandle==NULL) { goto Done; }
 Status=gBS->LocateHandleBuffer(ByProtocol,&gEfiSimpleFileSystemProtocolGuid,NULL,&Count,&Handles);
 if(EFI_ERROR(Status)) { goto Done; }
 for(I=0;I<Count;I++) {
   if(EFI_ERROR(gBS->HandleProtocol(Handles[I],&gEfiDevicePathProtocolGuid,(VOID **)&Dp)) ||
      DevicePathNodeLength(Dp)<sizeof(VENDOR_DEVICE_PATH) ||
      CompareMem(Dp,&mBkyDiskPath.Vendor,sizeof(VENDOR_DEVICE_PATH))!=0 ||
      EFI_ERROR(gBS->HandleProtocol(Handles[I],&gEfiPartitionInfoProtocolGuid,(VOID **)&Info)) ||
      Info->Type!=PARTITION_TYPE_GPT || Info->Info.Gpt.StartingLBA!=326656 ||
      Info->Info.Gpt.EndingLBA!=2719231) { continue; }
   Status=gBS->HandleProtocol(Handles[I],&gEfiSimpleFileSystemProtocolGuid,(VOID **)&Fs);
   if(EFI_ERROR(Status)) { continue; }
   Status=Fs->OpenVolume(Fs,&Root);if(EFI_ERROR(Status)) { continue; }
   Status=Root->Open(Root,&File,L"\\EFI\\BKY\\UfsPolicy.bin",EFI_FILE_MODE_READ,0);
   if(EFI_ERROR(Status)) { Root->Close(Root);Root=NULL;continue; }
   Size=4096;Status=File->Read(File,&Size,Config);
   if(!EFI_ERROR(Status) && Size==4096) {
     Size=1;Status=File->Read(File,&Size,&Extra);
     if(!EFI_ERROR(Status) && Size==0) {
       Status=BkyDiskRead(&mBkyDisk,mBkyMedia.MediaId,0,6*4096,Raw);
       if(!EFI_ERROR(Status)) {
         mBkyBootUfsPolicy=AllocatePool(BKY_POLICY_BYTES);
         if(mBkyBootUfsPolicy!=NULL && bky_policy_prepare(mBkyBootUfsPolicy,Config,Raw)!=0) {
           FreePool(mBkyBootUfsPolicy);mBkyBootUfsPolicy=NULL;
         }
       }
     }
   }
   File->Close(File);File=NULL;Root->Close(Root);Root=NULL;break;
 }
Done:
 if(Handles!=NULL) { FreePool(Handles); }
 if(Config!=NULL) { FreePool(Config); }if(Raw!=NULL) { FreePool(Raw); }
 if(mBkyBootUfsPolicy==NULL) {
   DEBUG((DEBUG_WARN,"BKY UFS policy unavailable; Windows protected driver must fail closed\n"));return;
 }
 DEBUG((DEBUG_WARN,"BKY UFS policy frozen: bytes=%u writable=%u GPT=memory-view only raw-header-crc=%08x model=%.16a serial=%.63a\n",
   BKY_POLICY_BYTES,bky_policy_get32(mBkyBootUfsPolicy+52),bky_policy_get32(mBkyBootUfsPolicy+176),
   mBkyBootUfsPolicy+88,mBkyBootUfsPolicy+112));
}
