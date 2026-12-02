// SPDX-License-Identifier: BSD-2-Clause-Patent
STATIC CONST struct {UINT64 Base,Length;} mBkyOsRam[]={
#include "BkyOsRamRanges.inc"
};
STATIC VOID BkyPublishOsMemory(VOID)
{
 UINTN I,Offset,Size,Key,Stride;
 UINT32 Version;
 EFI_STATUS Status;
 EFI_MEMORY_DESCRIPTOR *Map,*D;
 UINT64 Released=0,Conventional=0;
 volatile UINT32 Sample;
 // Every candidate was mapped WB but held allocated as BsData during DXE,
 // so controller initialization could only allocate from the proven heap.
 DEBUG((DEBUG_WARN,"BKY RAM publication begin: ranges=%Lu candidates=9959337984; no reserved region released\n",(UINT64)ARRAY_SIZE(mBkyOsRam)));
 Size=0;Status=gBS->GetMemoryMap(&Size,NULL,&Key,&Stride,&Version);
 if(Status!=EFI_BUFFER_TOO_SMALL) { return; }
 Size+=64*sizeof(EFI_MEMORY_DESCRIPTOR);Map=AllocatePool(Size);
 if(Map==NULL) { return; }
 Status=gBS->GetMemoryMap(&Size,Map,&Key,&Stride,&Version);
 if(EFI_ERROR(Status)) { FreePool(Map);return; }
 // Validate coverage and current type of ALL candidates before releasing any.
 for(I=0;I<ARRAY_SIZE(mBkyOsRam);I++) {
   UINT64 Covered=0;
   for(Offset=0;Offset<Size;Offset+=Stride) {
     UINT64 Low,High;D=(EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map+Offset);
     Low=MAX(D->PhysicalStart,mBkyOsRam[I].Base);
     High=MIN(D->PhysicalStart+EFI_PAGES_TO_SIZE(D->NumberOfPages),mBkyOsRam[I].Base+mBkyOsRam[I].Length);
     if(High>Low) {
       if(D->Type!=EfiBootServicesData) { DEBUG((DEBUG_WARN,"BKY RAM publication rejected: range=%Lu type=%u\n",(UINT64)I,D->Type));FreePool(Map);return; }
       Covered+=High-Low;
     }
   }
   if(Covered!=mBkyOsRam[I].Length) { DEBUG((DEBUG_WARN,"BKY RAM publication rejected: incomplete map coverage\n"));FreePool(Map);return; }
 }
 FreePool(Map);
 for(I=0;I<ARRAY_SIZE(mBkyOsRam);I++) {
   UINT64 Address=mBkyOsRam[I].Base,Left=mBkyOsRam[I].Length;
   DEBUG((DEBUG_WARN,"BKY RAM range begin: index=%Lu base=%Lx bytes=%Lu\n",(UINT64)I,Address,Left));
   // Only normal declared/recovery-managed RAM is sampled. Reserved/no-map
   // DDR has HOB-only descriptors and is NEVER sampled or cache-mapped.
   Sample=*(volatile UINT32 *)(UINTN)Address;
   Sample=*(volatile UINT32 *)(UINTN)(Address+Left-4);(VOID)Sample;
   while(Left!=0) {
     UINTN Chunk=(UINTN)MIN(Left,0x800000ULL);
     BkyServiceInheritedApWatchdog();
     // DEBUG firmware may poison freed pages. Limit each operation to 8MiB
     // so DDR clearing cannot starve the inherited watchdog for several GiB.
     Status=gBS->FreePages(Address,EFI_SIZE_TO_PAGES(Chunk));
     if(EFI_ERROR(Status)) { DEBUG((DEBUG_WARN,"BKY RAM release failed: address=%Lx status=%r released=%Lu\n",Address,Status,Released));return; }
     Address+=Chunk;Left-=Chunk;Released+=Chunk;
   }
   DEBUG((DEBUG_WARN,"BKY RAM range end: index=%Lu released=%Lu\n",(UINT64)I,Released));
 }
 Size=0;gBS->GetMemoryMap(&Size,NULL,&Key,&Stride,&Version);Size+=64*sizeof(EFI_MEMORY_DESCRIPTOR);Map=AllocatePool(Size);
 if(Map==NULL) { return; }
 Status=gBS->GetMemoryMap(&Size,Map,&Key,&Stride,&Version);
 if(!EFI_ERROR(Status)) {
   for(Offset=0;Offset<Size;Offset+=Stride) {
     D=(EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map+Offset);
     if(D->Type==EfiConventionalMemory) { Conventional+=EFI_PAGES_TO_SIZE(D->NumberOfPages); }
     DEBUG((DEBUG_WARN,"BKY RAM EFI map: type=%u base=%Lx pages=%Lu attr=%Lx\n",D->Type,D->PhysicalStart,D->NumberOfPages,D->Attribute));
   }
 }
 DEBUG((DEBUG_WARN,"BKY RAM publication end: status=%r released=%Lu conventional=%Lu descriptors=%Lu DMA-max=D41FFFFF\n",Status,Released,Conventional,(UINT64)(Size/Stride)));
 FreePool(Map);
}
