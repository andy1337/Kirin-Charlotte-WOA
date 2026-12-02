// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exact-build Kirin compatibility, applied to the already verified RAM image.
// Never changes ntoskrnl.exe on disk, signatures, CI, GPT, or licensing code.
// Count1 selects NT's native reserved-ASID0 allocator/flush path from its first
// initialization. MPAM/LSE2 use the previously validated common CPU minimum.
// HPD preserves the native helper body and selects its caller's native fallback.
typedef struct { UINT32 Rva; CONST UINT8 *Bytes; UINTN Size; } BKY_KERNEL_WINDOW;
typedef struct { UINT32 Rva, Before, After; } BKY_KERNEL_PATCH;
#include "BkyWindowsKernel2307.inc"
#define BKY_KERNEL_IMAGE_SIZE 0x1450000U

STATIC UINT32 BkyKernelU32(CONST UINT8 *P)
{
  return (UINT32)P[0]|((UINT32)P[1]<<8)|((UINT32)P[2]<<16)|((UINT32)P[3]<<24);
}

STATIC BOOLEAN BkyKernel2307Identity(CONST UINT8 *Image, UINTN Span)
{
  UINT32 Pe;
  if(Span<4096 || Image[0]!='M' || Image[1]!='Z') { return FALSE; }
  Pe=BkyKernelU32(Image+60);
  if(Pe>0x800 || Pe+0x108>Span || BkyKernelU32(Image+Pe)!=0x4550 ||
     Image[Pe+4]!=0x64 || Image[Pe+5]!=0xaa ||
     Image[Pe+24]!=0x0b || Image[Pe+25]!=0x02 ||
     BkyKernelU32(Image+Pe+8)!=0xbce57a82 ||
     BkyKernelU32(Image+Pe+24+56)!=BKY_KERNEL_IMAGE_SIZE ||
     Span<BKY_KERNEL_IMAGE_SIZE) { return FALSE; }
  return CompareMem(Image+BKY_KERNEL_RSDS_RVA,mBkyKernelRsds,sizeof(mBkyKernelRsds))==0;
}

// Validate ALL windows before any mutation. Allow only the complete original
// or complete patched image; mixed/unknown instructions are never repaired.
STATIC INTN BkyKernel2307State(CONST UINT8 *Image, UINTN Span)
{
  UINTN I,J; BOOLEAN Original=TRUE,Patched=TRUE;
  if(!BkyKernel2307Identity(Image,Span)) { return -1; }
  for(I=0;I<ARRAY_SIZE(mBkyKernelWindows);I++) {
    CONST BKY_KERNEL_WINDOW *W=&mBkyKernelWindows[I];
    for(J=0;J<W->Size;J++) {
      UINTN K; UINT8 Expected=W->Bytes[J], Value=Image[W->Rva+J];
      if(Value!=Expected) { Original=FALSE; }
      for(K=0;K<ARRAY_SIZE(mBkyKernelPatches);K++) {
        CONST BKY_KERNEL_PATCH *P=&mBkyKernelPatches[K];
        if(W->Rva+J>=P->Rva && W->Rva+J<P->Rva+4) {
          Expected=(UINT8)(P->After>>(8*(W->Rva+J-P->Rva))); break;
        }
      }
      if(Value!=Expected) { Patched=FALSE; }
    }
  }
  return Original?0:(Patched?1:-2);
}

STATIC INTN BkyPatchKernel2307(UINT8 *Image, UINTN Span)
{
  UINTN I; INTN State=BkyKernel2307State(Image,Span);
  if(State!=0) { return State; }
  for(I=0;I<ARRAY_SIZE(mBkyKernelPatches);I++) {
    CONST BKY_KERNEL_PATCH *P=&mBkyKernelPatches[I];
    CopyMem(Image+P->Rva,&P->After,4);
  }
  if(BkyKernel2307State(Image,Span)==1) { return 1; }
  for(I=0;I<ARRAY_SIZE(mBkyKernelPatches);I++) {
    CONST BKY_KERNEL_PATCH *P=&mBkyKernelPatches[I];
    CopyMem(Image+P->Rva,&P->Before,4);
  }
  return -3;
}

// Keep the validated seven-word CPU compatibility independent. Only this
// audited kernel's existing EFI shutdown fallback is selected, and only
// when SYSTEM_OFF is not supported and the board runtime pages exist.
STATIC BOOLEAN BkyKernelEfiShutdownEligible(UINT32 OffFeatures,BOOLEAN RuntimeMap)
{
  return RuntimeMap && (OffFeatures==0x80000000U || OffFeatures==0xffffffffU);
}

STATIC INTN BkyKernel2307ShutdownState(CONST UINT8 *Image,UINTN Span)
{
  UINTN I,Variant;
  if(!BkyKernel2307Identity(Image,Span)) { return -1; }
  for(Variant=0;Variant<2;Variant++) {
  BOOLEAN Original=TRUE,Patched=TRUE;
  CONST UINT8 *Guard=Variant==0 ? mBkyKernelShutdownGuard : mBkyKernelShutdownLoadedGuard;
  for(I=0;I<sizeof(mBkyKernelShutdownGuard);I++) {
    UINTN Rva=BKY_KERNEL_SHUTDOWN_RVA+I;
    UINT8 Expected=Guard[I],Value=Image[Rva];
    if(Value!=Expected) { Original=FALSE; }
    if(Rva>=BKY_KERNEL_SHUTDOWN_BRANCH && Rva<BKY_KERNEL_SHUTDOWN_BRANCH+4) {
      Expected=(UINT8)(BKY_KERNEL_SHUTDOWN_AFTER>>(8*(Rva-BKY_KERNEL_SHUTDOWN_BRANCH)));
    }
    if(Value!=Expected) { Patched=FALSE; }
  }
  if(Original) { return 0; }
  if(Patched) { return 1; }
  }
  return -2;
}

STATIC INTN BkyPatchKernel2307Shutdown(UINT8 *Image,UINTN Span,
                                      UINT32 OffFeatures,BOOLEAN RuntimeMap)
{
  UINT32 Word; INTN State;
  if(!BkyKernelEfiShutdownEligible(OffFeatures,RuntimeMap)) { return -4; }
  State=BkyKernel2307ShutdownState(Image,Span);
  if(State!=0) { return State; }
  Word=BKY_KERNEL_SHUTDOWN_AFTER;
  CopyMem(Image+BKY_KERNEL_SHUTDOWN_BRANCH,&Word,4);
  if(BkyKernel2307ShutdownState(Image,Span)==1) { return 1; }
  Word=BKY_KERNEL_SHUTDOWN_BEFORE;
  CopyMem(Image+BKY_KERNEL_SHUTDOWN_BRANCH,&Word,4);
  return -3;
}

STATIC INTN BkyKernel2307ResetState(CONST UINT8 *Image,UINTN Span)
{
  UINTN I,Variant;
  if(!BkyKernel2307Identity(Image,Span)) { return -1; }
  if(CompareMem(Image+BKY_KERNEL_SMC_RVA,mBkyKernelSmcGuard,sizeof(mBkyKernelSmcGuard))!=0) { return -2; }
  for(Variant=0;Variant<2;Variant++) {
    BOOLEAN Original=TRUE,Patched=TRUE;
    CONST UINT8 *Guard=Variant==0 ? mBkyKernelResetGuard : mBkyKernelResetLoadedGuard;
    for(I=0;I<sizeof(mBkyKernelResetGuard);I++) {
      UINTN Rva=BKY_KERNEL_RESET_RVA+I;
      UINT8 Expected=Guard[I],Value=Image[Rva];
      if(Value!=Expected) { Original=FALSE; }
      if(Rva>=BKY_KERNEL_RESET_SELECTOR && Rva<BKY_KERNEL_RESET_SELECTOR+4) {
        Expected=(UINT8)(BKY_KERNEL_RESET_AFTER>>(8*(Rva-BKY_KERNEL_RESET_SELECTOR)));
      }
      if(Value!=Expected) { Patched=FALSE; }
    }
    if(Original) { return 0; }
    if(Patched) { return 1; }
  }
  return -2;
}

STATIC INTN BkyPatchKernel2307Reset(UINT8 *Image,UINTN Span,BOOLEAN SmcResetSupported)
{
  UINT32 Word;INTN State;
  if(!SmcResetSupported) { return -4; }
  State=BkyKernel2307ResetState(Image,Span);
  if(State!=0) { return State; }
  Word=BKY_KERNEL_RESET_AFTER;CopyMem(Image+BKY_KERNEL_RESET_SELECTOR,&Word,4);
  if(BkyKernel2307ResetState(Image,Span)==1) { return 1; }
  Word=BKY_KERNEL_RESET_BEFORE;CopyMem(Image+BKY_KERNEL_RESET_SELECTOR,&Word,4);
  return -3;
}

#ifndef BKY_KERNEL_HOST_TEST
STATIC UINT8 *mBkyKernelMap;
STATIC UINTN mBkyKernelMapCapacity;

STATIC BOOLEAN BkyKernelLoaderMemory(EFI_MEMORY_DESCRIPTOR *D)
{
  return (D->Type==EfiLoaderCode || D->Type==EfiLoaderData) &&
         (D->Attribute&EFI_MEMORY_WB)!=0 &&
         (D->Attribute&(EFI_MEMORY_RO|EFI_MEMORY_RP))==0;
}

// Require complete coverage by readable/writable loader RAM, across descriptor
// boundaries too. No reserved memory, MMIO, firmware, or conventional RAM scan.
STATIC BOOLEAN BkyKernelMapped(UINT64 Base,UINT64 Length,UINTN Size,UINTN Stride)
{
  UINT64 End=Base+Length, Cursor=Base; UINTN Offset;
  if(End<Base) { return FALSE; }
  while(Cursor<End) {
    UINT64 Next=Cursor;
    for(Offset=0;Offset<Size;Offset+=Stride) {
      EFI_MEMORY_DESCRIPTOR *D=(VOID *)(mBkyKernelMap+Offset);
      UINT64 Top=D->PhysicalStart+EFI_PAGES_TO_SIZE(D->NumberOfPages);
      if(Top>=D->PhysicalStart && BkyKernelLoaderMemory(D) &&
         D->PhysicalStart<=Cursor && Top>Next) { Next=Top; }
    }
    if(Next==Cursor) { return FALSE; }
    Cursor=Next;
  }
  return TRUE;
}

STATIC VOID BkyWindowsKernelHandoff(VOID)
{
  EFI_STATUS Status; UINTN Size=mBkyKernelMapCapacity,Key,Stride,Offset;
  UINT32 Version; UINT64 Scanned=0; UINT8 *Found=NULL; UINTN Matches=0; INTN State;
  if(mBkyKernelMap==NULL) { return; }
  Status=gBS->GetMemoryMap(&Size,(VOID *)mBkyKernelMap,&Key,&Stride,&Version);
  if(EFI_ERROR(Status) || Stride<sizeof(EFI_MEMORY_DESCRIPTOR) || Size%Stride!=0) {
    DEBUG((DEBUG_WARN,"BKY KERNEL v163: memory-map unavailable status=%r; no writes\n",Status)); return;
  }
  for(Offset=0;Offset<Size;Offset+=Stride) {
    EFI_MEMORY_DESCRIPTOR *D=(VOID *)(mBkyKernelMap+Offset);
    UINT64 Address,Top=D->PhysicalStart+EFI_PAGES_TO_SIZE(D->NumberOfPages);
    if(!BkyKernelLoaderMemory(D) || Top<D->PhysicalStart || D->NumberOfPages>0x400000) { continue; }
    for(Address=D->PhysicalStart;Address<Top;Address+=4096) {
      UINT8 *Image=(VOID *)(UINTN)Address; Scanned+=4096;
      if(Image[0]!='M' || Image[1]!='Z') { continue; }
      if(BkyKernelMapped(Address,BKY_KERNEL_IMAGE_SIZE,Size,Stride) &&
         BkyKernel2307Identity(Image,BKY_KERNEL_IMAGE_SIZE)) { Found=Image; Matches++; }
    }
  }
  if(Matches!=1) {
    DEBUG((DEBUG_WARN,"BKY KERNEL v163: matches=%Lu scanned=%Lu; unsupported/missing/ambiguous image, no writes\n",(UINT64)Matches,Scanned)); return;
  }
  State=BkyPatchKernel2307(Found,BKY_KERNEL_IMAGE_SIZE);
  if(State==1) {
    UINTN I;
    for(I=0;I<ARRAY_SIZE(mBkyKernelPatches);I++) {
      UINT8 *Address=Found+mBkyKernelPatches[I].Rva;
      WriteBackDataCacheRange(Address,4); InvalidateInstructionCacheRange(Address,4);
    }
  }
  DEBUG((DEBUG_WARN,"BKY KERNEL v163: physical=%p state=%d scanned=%Lu; seven-word compatibility, RAM only; disk image unchanged\n",Found,State,Scanned));
  if(State==1) {
    INTN PowerState=BkyPatchKernel2307Shutdown(Found,BKY_KERNEL_IMAGE_SIZE,
                              mBkyPsciOffFeatures,mBkyPowerRuntimeMapReady);
    if(PowerState==1) {
      UINT8 *Address=Found+BKY_KERNEL_SHUTDOWN_BRANCH;
      WriteBackDataCacheRange(Address,4); InvalidateInstructionCacheRange(Address,4);
    }
    BkyPlatformTrace("BKY POWER handoff r6: EFI shutdown branch state=%d off-features=%08x runtime-map=%u; RAM only, CPU seven-word path retained\n",
                      PowerState,mBkyPsciOffFeatures,mBkyPowerRuntimeMapReady);
    PowerState=BkyPatchKernel2307Reset(Found,BKY_KERNEL_IMAGE_SIZE,
                          mBkyPsciSmcResetSupported && mBkyResetRuntimeMapReady);
    if(PowerState==1) {
      UINT8 *Address=Found+BKY_KERNEL_RESET_SELECTOR;
      WriteBackDataCacheRange(Address,4);InvalidateInstructionCacheRange(Address,4);
    }
    BkyPlatformTrace("BKY POWER handoff r11: native EFI reset route state=%d smc-reset-supported=%u runtime-map=%u; reset-time COLDBOOT reason only, CPU_ON remains HVC\n",
                      PowerState,mBkyPsciSmcResetSupported,mBkyResetRuntimeMapReady);
  }
}
#endif
