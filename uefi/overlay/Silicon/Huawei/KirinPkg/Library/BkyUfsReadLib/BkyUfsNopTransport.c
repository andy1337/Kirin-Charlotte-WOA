// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyUfsNopTransport.h>
#define POLLS 10000
STATIC BOOLEAN WaitZero (BKY_UFS_NOP_TRANSPORT *T, UINT32 Offset, UINT32 Mask)
{
 UINTN I;
 for(I=0;I<POLLS;I++) {
   if ((T->Read(T->Context,Offset)&Mask)==0) { return TRUE; }
   T->Delay(T->Context,100);
 }
 return FALSE;
}
STATIC EFI_STATUS
BkyUfsSubmitPrivate (BKY_UFS_NOP_TRANSPORT *T, UTP_TRD *D, UINT8 *Command, UINTN CommandSize, UINT8 Tag, BOOLEAN Probe, BOOLEAN Gpt, UINT64 Lba)
{
 UINT32 OldLo,OldHi,OldRun;
 EFI_PHYSICAL_ADDRESS CommandDma;
 EFI_STATUS Status;
 UINTN CommandBytes=Probe ? 144:64;
 UINTN I;
 UTP_TRD ExpectedD;
 UINT8 Expected[144];
 if(T==NULL || D==NULL || Command==NULL || T->Read==NULL || T->Write==NULL ||
    T->Delay==NULL || T->SyncForDevice==NULL || T->SyncForCpu==NULL) { return EFI_INVALID_PARAMETER; }
 if(T->Faulted || T->Submitted) { return EFI_ACCESS_DENIED; }
 T->Restored=FALSE;
 CommandDma=((UINT64)D->UcdBaU<<32)|((UINT64)D->UcdBa<<7);
 if(T->ListDma==0 || (T->ListDma&1023)!=0 || CommandSize<64 || D->Ocs!=15 ||
    Command[3]!=Tag || CommandDma==0 ||
    T->ListDma>MAX_UINT64-4095 || CommandDma>MAX_UINT64-(CommandBytes-1)) { return EFI_INVALID_PARAMETER; }
 if(Probe) {
   // Exactly three private pages: list, command/response/PRDT, data. Only
   // two explicitly encoded data-in commands are accepted. No caller CDB.
   if(CommandSize<144 || T->ListDma>MAX_UINT64-12287 || CommandDma!=T->ListDma+4096) { return EFI_INVALID_PARAMETER; }
   Status=Gpt ? BkyUfsBuildBlockRead(CommandDma,T->ListDma+8192,Lba,Tag,&ExpectedD,Expected,144) : BkyUfsBuildProbe(CommandDma,T->ListDma+8192,FALSE,Tag,&ExpectedD,Expected,144);
   if(EFI_ERROR(Status)) { return Status; }
   for(I=0;I<sizeof(ExpectedD);I++) {
     if(((UINT8 *)D)[I]!=((UINT8 *)&ExpectedD)[I]) { return EFI_INVALID_PARAMETER; }
   }
   for(I=0;I<144;I++) { if(Command[I]!=Expected[I]) { return EFI_INVALID_PARAMETER; } }
   if(T->ListDma<=0x4AFA1FFF && T->ListDma+12287>=0x4AFA1000) { return EFI_INVALID_PARAMETER; }
   if(T->ListDma+12287>MAX_UINT32 && (T->Read(T->Context,0)&(1U<<24))==0) { return EFI_UNSUPPORTED; }
 } else if(D->RuO!=8 || D->RuL!=8 || D->PrdtL!=0 || D->Dd!=0 || D->Ct!=1 || Command[0]!=0) {
   return EFI_INVALID_PARAMETER;
 }
 // Never alias either private object onto the inherited loader list. Also
 // reject overlap between the full reserved list page and command buffer.
 if ((T->ListDma<=0x4AFA1FFF && T->ListDma+4095>=0x4AFA1000) ||
     (CommandDma<=0x4AFA1FFF && CommandDma+(CommandBytes-1)>=0x4AFA1000) ||
     (T->ListDma<=CommandDma+(CommandBytes-1) && CommandDma<=T->ListDma+4095)) {
   return EFI_INVALID_PARAMETER;
 }
 // UFSHCI CAP bit24 advertises 64-bit addressing. No register writes may
 // occur if either DMA object needs an unsupported address width.
 if (((T->ListDma+4095)>MAX_UINT32 || (CommandDma+(CommandBytes-1))>MAX_UINT32) &&
     (T->Read(T->Context,0x00)&(1U<<24))==0) { return EFI_UNSUPPORTED; }
 // Transport must be called only after the board clock/reset/security guard.
 if((T->Read(T->Context,0x34)&1)==0 || (T->Read(T->Context,0x30)&0x0F)!=0x0F ||
    T->Read(T->Context,0x58)!=0 || T->Read(T->Context,0x78)!=0) { return EFI_NOT_READY; }
 OldLo=T->Read(T->Context,0x50);OldHi=T->Read(T->Context,0x54);OldRun=T->Read(T->Context,0x60);
 // Do not borrow an unknown owner or replace our own list under another session.
 if(OldLo!=0x4AFA1000 || OldHi!=0 || OldRun!=1) { return EFI_UNSUPPORTED; }
 T->Write(T->Context,0x60,0);
 if(!WaitZero(T,0x60,1)) { T->Faulted=TRUE;return EFI_TIMEOUT; }
 if(T->Read(T->Context,0x58)!=0 || T->Read(T->Context,0x78)!=0) {
   T->Faulted=TRUE;return EFI_NOT_READY;
 }
 T->SyncForDevice(T->Context);
 T->Write(T->Context,0x50,(UINT32)T->ListDma);
 T->Write(T->Context,0x54,(UINT32)(T->ListDma>>32));
 if(T->Read(T->Context,0x50)!=(UINT32)T->ListDma || T->Read(T->Context,0x54)!=(UINT32)(T->ListDma>>32)) {
   T->Faulted=TRUE;return EFI_DEVICE_ERROR;
 }
 T->Write(T->Context,0x60,1);
 if((T->Read(T->Context,0x60)&1)==0) { T->Faulted=TRUE;return EFI_DEVICE_ERROR; }
 T->Submitted=TRUE;
 T->Write(T->Context,0x58,1); // slot0 only; NOP or precisely validated data-in probe
 if(!WaitZero(T,0x58,1)) { T->Faulted=TRUE;return EFI_TIMEOUT; }
 T->SyncForCpu(T->Context);
 Status=Probe ? BkyUfsValidateProbe(D,Command,CommandSize,Tag) : BkyUfsValidateNop(D,Command,CommandSize,Tag);
 T->Write(T->Context,0x60,0);
 if(!WaitZero(T,0x60,1) || T->Read(T->Context,0x58)!=0) { T->Faulted=TRUE;return EFI_TIMEOUT; }
 T->Write(T->Context,0x50,OldLo);T->Write(T->Context,0x54,OldHi);T->Write(T->Context,0x60,OldRun);
 if(T->Read(T->Context,0x50)!=OldLo || T->Read(T->Context,0x54)!=OldHi || T->Read(T->Context,0x60)!=OldRun) {
   T->Faulted=TRUE;return EFI_DEVICE_ERROR;
 }
 T->Restored=TRUE;
 return Status;
}

EFI_STATUS BkyUfsSubmitNop(BKY_UFS_NOP_TRANSPORT *T,UTP_TRD *D,UINT8 *C,UINTN N,UINT8 Tag)
{ return BkyUfsSubmitPrivate(T,D,C,N,Tag,FALSE,FALSE,0); }
EFI_STATUS BkyUfsSubmitProbe(BKY_UFS_NOP_TRANSPORT *T,UTP_TRD *D,UINT8 *C,UINTN N,UINT8 Tag,BOOLEAN Gpt)
{ return BkyUfsSubmitPrivate(T,D,C,N,Tag,TRUE,Gpt,1); }

EFI_STATUS BkyUfsSubmitBlockRead(BKY_UFS_NOP_TRANSPORT *T,UTP_TRD *D,UINT8 *C,UINTN N,UINT8 Tag,UINT64 Lba)
{ return BkyUfsSubmitPrivate(T,D,C,N,Tag,TRUE,TRUE,Lba); }
