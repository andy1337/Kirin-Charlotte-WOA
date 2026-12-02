// SPDX-License-Identifier: BSD-2-Clause-Patent
// Captured charlotte sysctrl + hufs_plat.h, ufs_scorpio.c and ufshci.h.
// Diagnostic reads only. No controller enable, reset, UIC, doorbell, DMA writes.
STATIC VOID
BkyUfsSnapshot (VOID)
{
 UINT32 Clocks,Resets,Enable,Status;
 UINTN Index;
 CONST UINTN Sys=0xFB21B000, Host=0xFA500000;
 CONST UINT32 Offsets[]={0x00,0x08,0x10,0x30,0x34,0x50,0x54,0x58,0x60,0x70,0x74,0x78,0x80};
 DEBUG ((DEBUG_WARN,"BKY HUFS snapshot begin: tick=%Lu read-only\n",GetPerformanceCounter ()));
 Clocks=MmioRead32(Sys+0x1B8);Resets=MmioRead32(Sys+0x214);
 DEBUG ((DEBUG_WARN,"BKY HUFS guard: clken4=%08x resetstat1=%08x\n",Clocks,Resets));
 if ((Clocks & (1U<<14))==0 || (Resets & ((1U<<14)|(1U<<19)))!=0) {
   DEBUG ((DEBUG_WARN,"BKY HUFS snapshot skipped: inherited clock/reset guard fails; no host reads\n"));
   return;
 }
 // Clock/reset is a prerequisite, not a proof of link readiness or DMA ownership.
 for(Index=0;Index<ARRAY_SIZE(Offsets);Index++) {
   DEBUG ((DEBUG_WARN,"BKY HUFS read begin: offset=%03x\n",Offsets[Index]));
   Status=MmioRead32(Host+Offsets[Index]);
   DEBUG ((DEBUG_WARN,"BKY HUFS read end: offset=%03x value=%08x\n",Offsets[Index],Status));
 }
 Enable=MmioRead32(Host+0x34);
 if ((Enable&1)==0) {
   DEBUG ((DEBUG_WARN,"BKY HUFS snapshot end: HCE disabled; leave controller untouched\n"));
   return;
 }
 for(Index=0;Index<8;Index++) {
   UINT32 Doorbell,Run;
   // Vendor CORE_UTR read-only activity. Never use software can_queue=192 as
   // a descriptor count; vendor hardware path is eight cores/eight slots each.
   DEBUG ((DEBUG_WARN,"BKY HUFS core read begin: core=%Lu\n",(UINT64)Index));
   Doorbell=MmioRead32(Host+0x2014+Index*0x80);
   Run=MmioRead32(Host+0x201C+Index*0x80);
   DEBUG ((DEBUG_WARN,"BKY HUFS core: index=%Lu doorbell=%08x run=%08x\n",(UINT64)Index,Doorbell,Run));
 }
 // Read a bounded copy of the exact list pointer observed in v36. No scan of
 // arbitrary loader RAM, and no writes into its descriptors or command buffers.
 if (MmioRead32(Host+0x50)==0x4AFA1000 && MmioRead32(Host+0x54)==0 &&
     MmioRead32(Host+0x58)==0 && MmioRead32(Host+0x78)==0) {
   volatile UINT32 *List=(volatile UINT32 *)(UINTN)0x4AFA1000;
   DEBUG ((DEBUG_WARN,"BKY HUFS inherited-list begin: base=4AFA1000 bytes=32 read-only\n"));
   for(Index=0;Index<8;Index+=4) {
     DEBUG ((DEBUG_WARN,"BKY HUFS inherited: offset=%03x data=%08x/%08x/%08x/%08x\n",
       (UINT32)(Index*4),List[Index],List[Index+1],List[Index+2],List[Index+3]));
   }
   DEBUG ((DEBUG_WARN,"BKY HUFS inherited-list end: current-base=%08x doorbell=%08x\n",
     MmioRead32(Host+0x50),MmioRead32(Host+0x58)));
 } else {
   DEBUG ((DEBUG_WARN,"BKY HUFS inherited-list skipped: exact pointer/idle guard mismatch\n"));
 }
 DEBUG ((DEBUG_WARN,"BKY HUFS snapshot end: no DMA submitted, no ownership claimed\n"));
}
