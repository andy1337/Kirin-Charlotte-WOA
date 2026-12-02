// SPDX-License-Identifier: BSD-2-Clause-Patent
// HOST-VALIDATED CANDIDATE ONLY: exact 28000.3231 seven-word CPU RAM policy.
// Independent of 2307; no shutdown/reset, CI/CFG/security/signature/disk changes.
// Sequential emulation is NOT proof of live CPU/KVA/concurrency/hardware safety.
#ifndef BKY_WINDOWS_KERNEL3231_H
#define BKY_WINDOWS_KERNEL3231_H

typedef struct { UINT32 Rva; CONST UINT8 *Bytes; UINTN Size; } BKY3231_WINDOW;
typedef struct { UINT32 Rva, Before, After; } BKY3231_PATCH;
#include "BkyWindowsKernel3231.inc"
#define BKY3231_IMAGE_SIZE 0x1450000U

STATIC UINT32 Bky3231U32(CONST UINT8 *P)
{
  return (UINT32)P[0]|((UINT32)P[1]<<8)|((UINT32)P[2]<<16)|((UINT32)P[3]<<24);
}

STATIC BOOLEAN BkyKernel3231Identity(CONST UINT8 *Image, UINTN Span)
{
  UINT32 Pe;
  if(Image==NULL || Span<4096 || Image[0]!='M' || Image[1]!='Z') { return FALSE; }
  Pe=Bky3231U32(Image+60);
  if(Pe>0x800 || Pe+0x108>Span || Bky3231U32(Image+Pe)!=0x4550 ||
     Image[Pe+4]!=0x64 || Image[Pe+5]!=0xaa ||
     Image[Pe+24]!=0x0b || Image[Pe+25]!=0x02 ||
     Bky3231U32(Image+Pe+8)!=0x4a8f2c7fU ||
     Bky3231U32(Image+Pe+24+56)!=BKY3231_IMAGE_SIZE ||
     Span<BKY3231_IMAGE_SIZE) { return FALSE; }
  return CompareMem(Image+0x52298U,mBky3231Rsds,sizeof(mBky3231Rsds))==0;
}

// ALL complete windows must be original or ALL fully patched; never repair
// mixed, truncated, loader-adjusted, or otherwise unknown code. No wildcards.
STATIC INTN BkyKernel3231State(CONST UINT8 *Image, UINTN Span)
{
  UINTN I,J; BOOLEAN Original=TRUE,Patched=TRUE;
  if(!BkyKernel3231Identity(Image,Span)) { return -1; }
  for(I=0;I<ARRAY_SIZE(mBky3231Windows);I++) {
    CONST BKY3231_WINDOW *W=&mBky3231Windows[I];
    if(W->Rva>Span || W->Size>Span-W->Rva) { return -1; }
    for(J=0;J<W->Size;J++) {
      UINTN K; UINT8 Expected=W->Bytes[J],Value=Image[W->Rva+J];
      if(Value!=Expected) { Original=FALSE; }
      for(K=0;K<ARRAY_SIZE(mBky3231Patches);K++) {
        CONST BKY3231_PATCH *P=&mBky3231Patches[K];
        if(W->Rva+J>=P->Rva && W->Rva+J-P->Rva<4) {
          Expected=(UINT8)(P->After>>(8*(W->Rva+J-P->Rva))); break;
        }
      }
      if(Value!=Expected) { Patched=FALSE; }
    }
  }
  return Original?0:(Patched?1:-2);
}

STATIC INTN BkyPatchKernel3231(UINT8 *Image, UINTN Span)
{
  UINTN I; INTN State=BkyKernel3231State(Image,Span);
  if(State!=0) { return State; }
  for(I=0;I<ARRAY_SIZE(mBky3231Patches);I++) {
    CONST BKY3231_PATCH *P=&mBky3231Patches[I];
    CopyMem(Image+P->Rva,&P->After,4);
  }
  if(BkyKernel3231State(Image,Span)==1) { return 1; }
  for(I=0;I<ARRAY_SIZE(mBky3231Patches);I++) {
    CONST BKY3231_PATCH *P=&mBky3231Patches[I];
    CopyMem(Image+P->Rva,&P->Before,4);
  }
  return -3;
}

STATIC BOOLEAN Bky3231LoaderMemory(CONST EFI_MEMORY_DESCRIPTOR *D)
{
  return (D->Type==EfiLoaderCode || D->Type==EfiLoaderData) &&
         (D->Attribute&EFI_MEMORY_WB)!=0 &&
         (D->Attribute&(EFI_MEMORY_RO|EFI_MEMORY_RP))==0 &&
         (D->PhysicalStart&4095)==0 && D->NumberOfPages!=0 &&
         D->NumberOfPages<=0x400000 &&
         D->PhysicalStart+(D->NumberOfPages<<12)>=D->PhysicalStart;
}

STATIC BOOLEAN Bky3231Mapped(UINT64 Base, UINT64 Length,
                             CONST UINT8 *Map, UINTN Size, UINTN Stride)
{
  UINT64 End=Base+Length,Cursor=Base; UINTN Offset;
  if(End<Base) { return FALSE; }
  while(Cursor<End) {
    UINT64 Next=Cursor;
    for(Offset=0;Offset<Size;Offset+=Stride) {
      CONST EFI_MEMORY_DESCRIPTOR *D=(CONST VOID *)(Map+Offset);
      UINT64 Top;
      if(!Bky3231LoaderMemory(D)) { continue; }
      Top=D->PhysicalStart+(D->NumberOfPages<<12);
      if(D->PhysicalStart<=Cursor && Top>Next) { Next=Top; }
    }
    if(Next==Cursor) { return FALSE; }
    Cursor=Next;
  }
  return TRUE;
}

// Caller obtains a current GetMemoryMap snapshot in preallocated memory.
// Run only at the existing verified RAM-image handoff point, before execution,
// without allocation/events/map changes in between. No automatic invocation.
// Returns 1 complete/idempotent, -1 identity, -2 windows, -3 verify rollback,
// -4 malformed map, -5 missing/ambiguous. Selection is by identity BEFORE state.
// In particular, one valid and one unknown-window 3231 image is ambiguous.
STATIC INTN BkyWindowsKernel3231Handoff(CONST UINT8 *Map,UINTN Size,UINTN Stride)
{
  UINTN Offset,Matches=0,I; UINT8 *Found=NULL; INTN State;
  if(Map==NULL || Size==0 || Stride<sizeof(EFI_MEMORY_DESCRIPTOR) ||
     Stride%8!=0 || ((UINTN)Map&7)!=0 || Size%Stride!=0) { return -4; }
  for(Offset=0;Offset<Size;Offset+=Stride) {
    CONST EFI_MEMORY_DESCRIPTOR *D=(CONST VOID *)(Map+Offset);
    UINT64 Address,Top;
    if(!Bky3231LoaderMemory(D)) { continue; }
    Top=D->PhysicalStart+(D->NumberOfPages<<12);
    for(Address=D->PhysicalStart;Address<Top;Address+=4096) {
      UINT8 *Image;
      if(Address>(UINT64)(~(UINTN)0)-4095 ||
         !Bky3231Mapped(Address,4096,Map,Size,Stride)) { continue; }
      Image=(VOID *)(UINTN)Address;
      if(Image[0]!='M' || Image[1]!='Z') { continue; }
      if(Bky3231Mapped(Address,BKY3231_IMAGE_SIZE,Map,Size,Stride) &&
         BkyKernel3231Identity(Image,BKY3231_IMAGE_SIZE)) {
        Found=Image; Matches++;
        if(Matches>1) { return -5; }
      }
    }
  }
  if(Matches!=1) { return -5; }
  State=BkyPatchKernel3231(Found,BKY3231_IMAGE_SIZE);
  if(State==1) {
    for(I=0;I<ARRAY_SIZE(mBky3231Patches);I++) {
#ifndef BKY_KERNEL3231_HOST_TEST
      UINT8 *Address=Found+mBky3231Patches[I].Rva;
      WriteBackDataCacheRange(Address,4);
      InvalidateInstructionCacheRange(Address,4);
#else
      (VOID)I;
#endif
    }
  }
  return State;
}
#endif
