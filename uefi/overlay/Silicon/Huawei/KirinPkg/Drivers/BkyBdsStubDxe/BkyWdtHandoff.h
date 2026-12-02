// SPDX-License-Identifier: BSD-2-Clause-Patent
// Vendor wdt_v500.c disable sequence; retain clock and thresholds for return.
typedef struct {UINT32 Enable,InterruptMask,ResetMask;BOOLEAN Saved;} BKY_WDT_OS_STATE;
STATIC EFI_STATUS BkyStopWatchdogForOs(BKY_WDT_OS_STATE *S)
{
 CONST UINTN B=0xFF4E1000;
 if(S->Saved) { return EFI_SUCCESS; }
 S->Enable=MmioRead32(B+0x14);S->InterruptMask=MmioRead32(B+0x20);S->ResetMask=MmioRead32(B+0x24);
 if((S->Enable&1)==0) { return EFI_SUCCESS; }
 MmioWrite32(B,0x1AAEE533);MmioWrite32(B+0x20,1);MmioWrite32(B+0x24,1);MmioWrite32(B+0x14,0);MmioWrite32(B+4,1);
 (VOID)MmioRead32(B);(VOID)MmioRead32(B+4);MemoryFence();
 S->Saved=TRUE;
 return (MmioRead32(B+0x14)&1)==0 ? EFI_SUCCESS:EFI_DEVICE_ERROR;
}
STATIC EFI_STATUS BkyRestoreWatchdogFromOs(BKY_WDT_OS_STATE *S)
{
 CONST UINTN B=0xFF4E1000;
 if(!S->Saved) { return EFI_SUCCESS; }
 MmioWrite32(B,0x1AAEE533);MmioWrite32(B+0x20,S->InterruptMask);MmioWrite32(B+0x24,S->ResetMask);
 MmioWrite32(B+0x18,1);MmioWrite32(B+0x14,S->Enable);MmioWrite32(B+4,1);
 (VOID)MmioRead32(B);(VOID)MmioRead32(B+4);MemoryFence();
 if(MmioRead32(B+0x14)!=S->Enable) { return EFI_DEVICE_ERROR; }
 S->Saved=FALSE;return EFI_SUCCESS;
}
