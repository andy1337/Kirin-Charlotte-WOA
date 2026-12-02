// SPDX-License-Identifier: BSD-2-Clause-Patent
// NOP followed by restricted read-only LUN3 capacity/GPT probes.
// Never borrow loader buffers or recover by reset.
#include <Library/BkyUfsNopTransport.h>
#include <Library/CacheMaintenanceLib.h>
typedef struct { UINT8 *Memory; UINTN Writes; UINTN Pages; BOOLEAN Quiet; } BKY_NOP_CONTEXT;
STATIC UINT32 BkyNopRead(VOID *Context,UINT32 Offset)
{
 return MmioRead32(0xFA500000+Offset);
}
STATIC VOID BkyNopWrite(VOID *Context,UINT32 Offset,UINT32 Value)
{
 BKY_NOP_CONTEXT *C=Context;
 if(!C->Quiet) DEBUG((DEBUG_WARN,"BKY HUFS private MMIO write: sequence=%Lu offset=%03x value=%08x\n",(UINT64)++C->Writes,Offset,Value));
 MmioWrite32(0xFA500000+Offset,Value);MemoryFence();
}
STATIC VOID BkyNopDelay(VOID *Context,UINTN Us) { MicroSecondDelay(Us); }
STATIC VOID BkyNopSync(VOID *Context)
{
 BKY_NOP_CONTEXT *C=Context;
 WriteBackInvalidateDataCacheRange(C->Memory,EFI_PAGES_TO_SIZE(C->Pages));MemoryFence();
}
STATIC BOOLEAN BkyUfsNopProbe(VOID)
{
 EFI_PHYSICAL_ADDRESS Pages=0xD41FFFFF;
 EFI_STATUS Status;
 EFI_TPL OldTpl;
 BKY_NOP_CONTEXT C;
 BKY_UFS_NOP_TRANSPORT T;
 UTP_TRD *D;
 UINT8 *Command;
 UINTN I;
 DEBUG((DEBUG_WARN,"BKY NOP probe begin: one-shot NOP only; no storage command\n"));
 if((MmioRead32(0xFB21B1B8)&(1U<<14))==0 ||
    (MmioRead32(0xFB21B214)&((1U<<14)|(1U<<19)))!=0) {
   DEBUG((DEBUG_WARN,"BKY NOP skipped: clock/reset guard\n"));return FALSE;
 }
 // No UFS interrupt owner exists in this firmware. Do not silently replace
 // an inherited interrupt configuration to make a diagnostic run.
 if(MmioRead32(0xFA500024)!=0) {
   DEBUG((DEBUG_WARN,"BKY NOP skipped: inherited IE=%08x requires interrupt ownership\n",MmioRead32(0xFA500024)));return FALSE;
 }
 for(I=0;I<8;I++) {
   if(MmioRead32(0xFA502014+I*0x80)!=0 || MmioRead32(0xFA50201C+I*0x80)!=0) {
     DEBUG((DEBUG_WARN,"BKY NOP skipped: vendor core active\n"));return FALSE;
   }
 }
 Status=gBS->AllocatePages(AllocateMaxAddress,EfiReservedMemoryType,2,&Pages);
 if(EFI_ERROR(Status)) { DEBUG((DEBUG_WARN,"BKY NOP allocation: %r\n",Status));return FALSE; }
 // Only the identity mapped DXE heap is accepted; never widen the RAM map
 // or allocate from undocumented loader memory for this experiment.
 if(Pages<0xD0200000 || Pages>0xD4200000-EFI_PAGES_TO_SIZE(2)) {
   DEBUG((DEBUG_WARN,"BKY NOP skipped: allocation outside proven heap=%Lx\n",Pages));
   gBS->FreePages(Pages,2);return FALSE;
 }
 ZeroMem((VOID *)(UINTN)Pages,EFI_PAGES_TO_SIZE(2));
 D=(UTP_TRD *)(UINTN)Pages;Command=(UINT8 *)(UINTN)(Pages+EFI_PAGE_SIZE);
 Status=BkyUfsBuildNop(Pages+EFI_PAGE_SIZE,0x42,D,Command,64);
 if(EFI_ERROR(Status)) { gBS->FreePages(Pages,2);return FALSE; }
 ZeroMem(&C,sizeof(C));C.Memory=(UINT8 *)(UINTN)Pages;C.Pages=2;
 ZeroMem(&T,sizeof(T));T.Context=&C;T.Read=BkyNopRead;T.Write=BkyNopWrite;
 T.Delay=BkyNopDelay;T.SyncForDevice=BkyNopSync;T.SyncForCpu=BkyNopSync;T.ListDma=Pages;
 DEBUG((DEBUG_WARN,"BKY NOP private memory: list=%Lx command=%Lx bytes=8192; identity DMA hypothesis\n",Pages,Pages+EFI_PAGE_SIZE));
 BkyServiceInheritedApWatchdog();
 OldTpl=gBS->RaiseTPL(TPL_NOTIFY);
 Status=BkyUfsSubmitNop(&T,D,Command,64,0x42);
 gBS->RestoreTPL(OldTpl);
 BkyServiceInheritedApWatchdog();
 // Keep both pages reserved for this entire boot even after successful
 // restoration. No error path can accidentally free device-owned memory.
 DEBUG((DEBUG_WARN,"BKY NOP result: status=%r submitted=%u restored=%u faulted=%u OCS=%u response=%02x tag=%02x memory-pinned=1\n",
   Status,T.Submitted,T.Restored,T.Faulted,D->Ocs,Command[32],Command[35]));
 return !EFI_ERROR(Status) && T.Restored && !T.Faulted;
}

STATIC BOOLEAN BkyUfsProbeReadOnce(BKY_NOP_CONTEXT *C,BOOLEAN Gpt)
{
 BKY_UFS_NOP_TRANSPORT T;
 UTP_TRD *D=(UTP_TRD *)(VOID *)C->Memory;
 UINT8 *Command=C->Memory+4096;
 EFI_STATUS Status;
 EFI_TPL OldTpl;
 UINTN I;
 // Previous request must have restored the loader list successfully before
 // caller reuses these private pages for the next separately validated read.
 BkyNopSync(C);ZeroMem(C->Memory,8192);SetMem(C->Memory+8192,4096,0xA5);
 Status=BkyUfsBuildProbe((UINTN)Command,(UINTN)(C->Memory+8192),Gpt,0x43,D,Command,144);
 if(EFI_ERROR(Status)) { return FALSE; }
 ZeroMem(&T,sizeof(T));T.Context=C;T.Read=BkyNopRead;T.Write=BkyNopWrite;
 T.Delay=BkyNopDelay;T.SyncForDevice=BkyNopSync;T.SyncForCpu=BkyNopSync;T.ListDma=(UINTN)C->Memory;
 DEBUG((DEBUG_WARN,"BKY UFS data-in begin: kind=%a lun=3 bytes=%u list=%Lx data=%Lx\n",
   Gpt?"GPT-LBA1":"CAPACITY16",Gpt?4096:32,T.ListDma,T.ListDma+8192));
 if(MmioRead32(0xFA500024)!=0) { DEBUG((DEBUG_WARN,"BKY UFS data-in skipped: IE changed\n"));return FALSE; }
 BkyServiceInheritedApWatchdog();OldTpl=gBS->RaiseTPL(TPL_NOTIFY);
 Status=BkyUfsSubmitProbe(&T,D,Command,144,0x43,Gpt);
 gBS->RestoreTPL(OldTpl);BkyServiceInheritedApWatchdog();
 DEBUG((DEBUG_WARN,"BKY UFS data-in result: kind=%a status=%r submitted=%u restored=%u faulted=%u OCS=%u response=%02x scsi=%02x memory-pinned=1\n",
   Gpt?"GPT-LBA1":"CAPACITY16",Status,T.Submitted,T.Restored,T.Faulted,D->Ocs,Command[32],Command[39]));
 for(I=32;I<96;I+=16) {
   UINT32 *R=(UINT32 *)(VOID *)(Command+I);
   DEBUG((DEBUG_WARN,"BKY UFS response: offset=%02x data=%08x/%08x/%08x/%08x\n",(UINT32)(I-32),R[0],R[1],R[2],R[3]));
 }
 return !EFI_ERROR(Status) && T.Restored && !T.Faulted;
}
STATIC BOOLEAN BkyUfsReadProbe(VOID)
{
 EFI_PHYSICAL_ADDRESS Pages=0xD41FFFFF;
 EFI_STATUS Status;
 BKY_NOP_CONTEXT C;
 BKY_UFS_CAPACITY Capacity;
 Status=gBS->AllocatePages(AllocateMaxAddress,EfiReservedMemoryType,3,&Pages);
 if(EFI_ERROR(Status)) { DEBUG((DEBUG_WARN,"BKY UFS read allocation: %r\n",Status));return FALSE; }
 if(Pages<0xD0200000 || Pages>0xD4200000-EFI_PAGES_TO_SIZE(3)) {
   gBS->FreePages(Pages,3);return FALSE;
 }
 ZeroMem((VOID *)(UINTN)Pages,EFI_PAGES_TO_SIZE(3));
 ZeroMem(&C,sizeof(C));C.Memory=(UINT8 *)(UINTN)Pages;C.Pages=3;
 if(!BkyUfsProbeReadOnce(&C,FALSE)) { return FALSE; }
 ZeroMem(&Capacity,sizeof(Capacity));
 Status=BkyUfsParseCapacity(C.Memory+8192,32,TRUE,&Capacity);
 DEBUG((DEBUG_WARN,"BKY UFS capacity parsed: status=%r last=%Lu block=%u\n",Status,Capacity.LastBlock,Capacity.BlockSize));
 if(EFI_ERROR(Status) || Capacity.LastBlock!=125014015 || Capacity.BlockSize!=4096) {
   DEBUG((DEBUG_WARN,"BKY UFS GPT read skipped: capacity does not match recovery reference\n"));return FALSE;
 }
 if(!BkyUfsProbeReadOnce(&C,TRUE)) { return FALSE; }
 if(CompareMem(C.Memory+8192,"EFI PART",8)!=0) { return FALSE; }
 DEBUG((DEBUG_WARN,"BKY UFS GPT header readable: LUN3 LBA1 signature=EFI-PART; raw block verified in v39\n"));
 return TRUE;
}
