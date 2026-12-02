/* Public release: replace synthetic identity values with target configuration. */
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Boot-services-only, read-only LUN3 Block I/O. No write/reset/link commands.
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Protocol/PartitionInfo.h>
#include "BkyGptIdentity.h"
STATIC EFI_BLOCK_IO_PROTOCOL mBkyDisk;
STATIC EFI_BLOCK_IO_MEDIA mBkyMedia;
STATIC EFI_HANDLE mBkyDiskHandle;
STATIC BKY_NOP_CONTEXT mBkyDiskDma;
STATIC BOOLEAN mBkyDiskBusy,mBkyDiskFaulted;
STATIC UINT64 mBkyDiskReads;
#pragma pack(push,1)
STATIC struct {
 VENDOR_DEVICE_PATH Vendor;
 EFI_DEVICE_PATH_PROTOCOL End;
} mBkyDiskPath;
#pragma pack(pop)
STATIC BOOLEAN BkyDiskGuard(VOID)
{
 UINTN I;
 if((MmioRead32(0xFB21B1B8)&(1U<<14))==0 ||
    (MmioRead32(0xFB21B214)&((1U<<14)|(1U<<19)))!=0 || MmioRead32(0xFA500024)!=0) { return FALSE; }
 for(I=0;I<8;I++) {
   if(MmioRead32(0xFA502014+I*0x80)!=0 || MmioRead32(0xFA50201C+I*0x80)!=0) { return FALSE; }
 }
 return TRUE;
}
STATIC EFI_STATUS EFIAPI BkyDiskReset(EFI_BLOCK_IO_PROTOCOL *This,BOOLEAN Extended)
{
 // This protocol cannot reset hardware or clear a fault left by uncertain DMA.
 if(This!=&mBkyDisk) { return EFI_INVALID_PARAMETER; }
 return mBkyDiskFaulted ? EFI_DEVICE_ERROR:EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI BkyDiskWrite(EFI_BLOCK_IO_PROTOCOL *This,UINT32 MediaId,EFI_LBA Lba,UINTN Size,VOID *Buffer)
{
 return EFI_WRITE_PROTECTED;
}
STATIC EFI_STATUS EFIAPI BkyDiskFlush(EFI_BLOCK_IO_PROTOCOL *This)
{
 return This==&mBkyDisk ? EFI_SUCCESS:EFI_INVALID_PARAMETER;
}
STATIC EFI_STATUS EFIAPI BkyDiskRead(EFI_BLOCK_IO_PROTOCOL *This,UINT32 MediaId,EFI_LBA Lba,UINTN Size,VOID *Buffer)
{
 EFI_STATUS Status=EFI_SUCCESS;
 EFI_TPL OldTpl;
 UINTN Offset;
 if(This!=&mBkyDisk) { return EFI_INVALID_PARAMETER; }
 if(MediaId!=mBkyMedia.MediaId) { return EFI_MEDIA_CHANGED; }
 if(Size==0) { return EFI_SUCCESS; }
 if(Buffer==NULL) { return EFI_INVALID_PARAMETER; }
 if(Size%4096!=0) { return EFI_BAD_BUFFER_SIZE; }
 if(Lba>mBkyMedia.LastBlock || Size/4096-1>mBkyMedia.LastBlock-Lba) { return EFI_INVALID_PARAMETER; }
 OldTpl=gBS->RaiseTPL(TPL_NOTIFY);
 if(mBkyDiskBusy || mBkyDiskFaulted) { gBS->RestoreTPL(OldTpl);return EFI_NOT_READY; }
 mBkyDiskBusy=TRUE;gBS->RestoreTPL(OldTpl);
 for(Offset=0;Offset<Size;Offset+=4096) {
   BKY_UFS_NOP_TRANSPORT T;
   UTP_TRD *D=(UTP_TRD *)(VOID *)mBkyDiskDma.Memory;
   UINT8 *Command=mBkyDiskDma.Memory+4096;
   BkyServiceInheritedApWatchdog();OldTpl=gBS->RaiseTPL(TPL_NOTIFY);
   if(!BkyDiskGuard()) { Status=EFI_NOT_READY;gBS->RestoreTPL(OldTpl);break; }
   BkyNopSync(&mBkyDiskDma);ZeroMem(mBkyDiskDma.Memory,12288);
   Status=BkyUfsBuildBlockRead((UINTN)Command,(UINTN)(mBkyDiskDma.Memory+8192),Lba+Offset/4096,0x44,D,Command,144);
   ZeroMem(&T,sizeof(T));T.Context=&mBkyDiskDma;T.Read=BkyNopRead;T.Write=BkyNopWrite;
   T.Delay=BkyNopDelay;T.SyncForDevice=BkyNopSync;T.SyncForCpu=BkyNopSync;T.ListDma=(UINTN)mBkyDiskDma.Memory;
   if(!EFI_ERROR(Status)) { Status=BkyUfsSubmitBlockRead(&T,D,Command,144,0x44,Lba+Offset/4096); }
   if(T.Faulted || (T.Submitted && !T.Restored)) { mBkyDiskFaulted=TRUE; }
   if(!EFI_ERROR(Status) && (!T.Restored || !T.Submitted)) { Status=EFI_DEVICE_ERROR;mBkyDiskFaulted=TRUE; }
   if(!EFI_ERROR(Status)) { CopyMem((UINT8 *)Buffer+Offset,mBkyDiskDma.Memory+8192,4096); }
   gBS->RestoreTPL(OldTpl);BkyServiceInheritedApWatchdog();
   mBkyDiskReads++;
   if(mBkyDiskReads<=8 || (mBkyDiskReads%16384)==0 || EFI_ERROR(Status)) {
     DEBUG((DEBUG_WARN,"BKY BlockIo read: n=%Lu lba=%Lu status=%r OCS=%u scsi=%02x restored=%u faulted=%u\n",
       mBkyDiskReads,Lba+Offset/4096,Status,D->Ocs,Command[39],T.Restored,mBkyDiskFaulted));
   }
   if(EFI_ERROR(Status)) { break; }
 }
 OldTpl=gBS->RaiseTPL(TPL_NOTIFY);mBkyDiskBusy=FALSE;gBS->RestoreTPL(OldTpl);
 return Status;
}
STATIC BOOLEAN BkyDiskReferenceTest(VOID)
{
 STATIC CONST struct { UINT64 Lba;UINT32 Crc; } Cases[]={{0,0x5055424c},{2,0x5055424c},{3,0x5055424c},{255,0x5055424c}};
 UINT8 *Raw=AllocatePool(5*4096+1);
 UINTN I;
 EFI_STATUS Status;
 UINT32 Crc;
 if(Raw==NULL) { return FALSE; }
 for(I=0;I<ARRAY_SIZE(Cases);I++) {
   Status=BkyDiskRead(&mBkyDisk,mBkyMedia.MediaId,Cases[I].Lba,4096,Raw+1);
   Crc=0;
   if(!EFI_ERROR(Status)) { Status=gBS->CalculateCrc32(Raw+1,4096,&Crc); }
   DEBUG((DEBUG_WARN,"BKY BlockIo reference: lba=%Lu status=%r crc=%08x expected=%08x match=%u\n",
     Cases[I].Lba,Status,Crc,Cases[I].Crc,!EFI_ERROR(Status) && Crc==Cases[I].Crc));
   if(EFI_ERROR(Status) || Crc!=Cases[I].Crc) { FreePool(Raw);return FALSE; }
 }
 // A legitimate userdata repartition changes the header and entry CRCs.
 // Validate the current GPT and the unchanged first86 entries instead of
 // requiring the old header's whole-sector CRC.
 Status=BkyDiskRead(&mBkyDisk,mBkyMedia.MediaId,1,5*4096,Raw+1);
 if(EFI_ERROR(Status) || !BkyValidateDiskGpt(Raw+1,Raw+1+4096)) {
   DEBUG((DEBUG_WARN,"BKY BlockIo GPT identity: FAILED status=%r; no disk registered\n",Status));
   FreePool(Raw);return FALSE;
 }
 DEBUG((DEBUG_WARN,"BKY BlockIo GPT identity: current header/table CRC valid; first86 unchanged; userdata arena valid\n"));
 FreePool(Raw);return TRUE;
}
STATIC VOID BkyDiskPartitionSummary(VOID)
{
 EFI_HANDLE *Handles=NULL;
 EFI_BLOCK_IO_PROTOCOL *Io;
 EFI_PARTITION_INFO_PROTOCOL *Info;
 EFI_DEVICE_PATH_PROTOCOL *Dp;
 EFI_STATUS Status;
 UINTN Count=0,I,Partitions=0;
 Status=gBS->LocateHandleBuffer(ByProtocol,&gEfiBlockIoProtocolGuid,NULL,&Count,&Handles);
 if(EFI_ERROR(Status)) { DEBUG((DEBUG_WARN,"BKY BlockIo enumerate: %r\n",Status));return; }
 for(I=0;I<Count;I++) {
   if(EFI_ERROR(gBS->HandleProtocol(Handles[I],&gEfiDevicePathProtocolGuid,(VOID **)&Dp)) ||
      DevicePathNodeLength(Dp)<sizeof(VENDOR_DEVICE_PATH) ||
      CompareMem(Dp,&mBkyDiskPath.Vendor,sizeof(VENDOR_DEVICE_PATH))!=0 ||
      EFI_ERROR(gBS->HandleProtocol(Handles[I],&gEfiBlockIoProtocolGuid,(VOID **)&Io)) ||
      !Io->Media->LogicalPartition) { continue; }
   Partitions++;
   Status=gBS->HandleProtocol(Handles[I],&gEfiPartitionInfoProtocolGuid,(VOID **)&Info);
   if(!EFI_ERROR(Status) && Info->Type==PARTITION_TYPE_GPT) {
     DEBUG((DEBUG_WARN,"BKY BlockIo partition: n=%Lu name=%.36s first=%Lu last=%Lu readonly=%u\n",
       (UINT64)Partitions,Info->Info.Gpt.PartitionName,Info->Info.Gpt.StartingLBA,Info->Info.Gpt.EndingLBA,Io->Media->ReadOnly));
   }
 }
 DEBUG((DEBUG_WARN,"BKY BlockIo partition summary: count=%Lu current-GPT reads=%Lu faulted=%u\n",
   (UINT64)Partitions,mBkyDiskReads,mBkyDiskFaulted));
 FreePool(Handles);
}
STATIC VOID BkyInstallReadOnlyDisk(VOID)
{
 EFI_PHYSICAL_ADDRESS Pages=0xD41FFFFF;
 EFI_STATUS Status;
 EFI_GUID Guid={0x40be8959,0x3a6c,0x46ef,{0x99,0x52,0xca,0x45,0x2b,0x88,0xa9,0x04}};
 Status=gBS->AllocatePages(AllocateMaxAddress,EfiReservedMemoryType,3,&Pages);
 if(EFI_ERROR(Status)) { return; }
 if(Pages<0xD0200000 || Pages>0xD4200000-12288) { gBS->FreePages(Pages,3);return; }
 ZeroMem((VOID *)(UINTN)Pages,12288);ZeroMem(&mBkyDiskDma,sizeof(mBkyDiskDma));
 mBkyDiskDma.Memory=(UINT8 *)(UINTN)Pages;mBkyDiskDma.Pages=3;mBkyDiskDma.Quiet=TRUE;
 ZeroMem(&mBkyMedia,sizeof(mBkyMedia));mBkyMedia.MediaId=0x424B5903;
 mBkyMedia.MediaPresent=TRUE;mBkyMedia.ReadOnly=TRUE;mBkyMedia.BlockSize=4096;
 mBkyMedia.IoAlign=1;mBkyMedia.LastBlock=125014015;mBkyMedia.LogicalBlocksPerPhysicalBlock=1;
 ZeroMem(&mBkyDisk,sizeof(mBkyDisk));mBkyDisk.Revision=EFI_BLOCK_IO_PROTOCOL_REVISION3;
 mBkyDisk.Media=&mBkyMedia;mBkyDisk.Reset=BkyDiskReset;mBkyDisk.ReadBlocks=BkyDiskRead;
 mBkyDisk.WriteBlocks=BkyDiskWrite;mBkyDisk.FlushBlocks=BkyDiskFlush;
 ZeroMem(&mBkyDiskPath,sizeof(mBkyDiskPath));mBkyDiskPath.Vendor.Header.Type=HARDWARE_DEVICE_PATH;
 mBkyDiskPath.Vendor.Header.SubType=HW_VENDOR_DP;
 SetDevicePathNodeLength(&mBkyDiskPath.Vendor.Header,sizeof(VENDOR_DEVICE_PATH));
 CopyMem(&mBkyDiskPath.Vendor.Guid,&Guid,sizeof(Guid));
 mBkyDiskPath.End.Type=END_DEVICE_PATH_TYPE;mBkyDiskPath.End.SubType=END_ENTIRE_DEVICE_PATH_SUBTYPE;
 SetDevicePathNodeLength(&mBkyDiskPath.End,sizeof(EFI_DEVICE_PATH_PROTOCOL));
 if(!BkyDiskReferenceTest()) {
   mBkyDiskFaulted=TRUE;DEBUG((DEBUG_WARN,"BKY BlockIo install skipped: reference check failed\n"));return;
 }
 Status=gBS->InstallMultipleProtocolInterfaces(&mBkyDiskHandle,&gEfiBlockIoProtocolGuid,&mBkyDisk,
   &gEfiDevicePathProtocolGuid,&mBkyDiskPath,NULL);
 DEBUG((DEBUG_WARN,"BKY BlockIo install: status=%r lun=3 blocks=125014016 block=4096 readonly=1\n",Status));
 if(!EFI_ERROR(Status)) {
   Status=gBS->ConnectController(mBkyDiskHandle,NULL,NULL,TRUE);
   DEBUG((DEBUG_WARN,"BKY BlockIo connect: status=%r reads=%Lu faulted=%u\n",Status,mBkyDiskReads,mBkyDiskFaulted));
   BkyDiskPartitionSummary();
 }
}
