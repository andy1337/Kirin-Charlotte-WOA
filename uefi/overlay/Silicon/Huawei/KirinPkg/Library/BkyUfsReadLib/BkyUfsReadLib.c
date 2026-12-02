// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyUfsReadLib.h>
#include <Library/BaseMemoryLib.h>
STATIC UINT64 ReadBe (CONST UINT8 *Data, UINTN Bytes)
{
 UINT64 Value=0;
 while (Bytes-- != 0) { Value=(Value<<8)|*Data++; }
 return Value;
}
STATIC VOID WriteBe (UINT8 *Data, UINTN Bytes, UINT64 Value)
{
 while (Bytes != 0) { Data[--Bytes]=(UINT8)Value; Value>>=8; }
}
EFI_STATUS
BkyUfsParseCapacity (CONST UINT8 *Data, UINTN Size, BOOLEAN Capacity16, BKY_UFS_CAPACITY *Capacity)
{
 UINT64 Last;
 UINT32 Block;
 if (Capacity == NULL) { return EFI_INVALID_PARAMETER; }
 Capacity->Valid=FALSE;
 if (Data == NULL || Size < (Capacity16 ? 32U:8U)) { return EFI_BAD_BUFFER_SIZE; }
 Last=ReadBe(Data,Capacity16 ? 8:4);
 // READ CAPACITY(10) sentinel is a request to use (16), not a real capacity.
 if (!Capacity16 && Last==MAX_UINT32) { return EFI_NOT_READY; }
 Block=(UINT32)ReadBe(Data+(Capacity16 ? 8:4),4);
 // Bound supported physical blocks and arithmetic; never reinterpret Linux
 // sysfs size's 512-byte units as this device's 4096-byte logical blocks.
 if (Last==MAX_UINT64 || Block<512 || Block>65536 || (Block&(Block-1))!=0) { return EFI_UNSUPPORTED; }
 if (Last+1 > MAX_UINT64/Block) { return EFI_UNSUPPORTED; }
 Capacity->LastBlock=Last;Capacity->BlockSize=Block;Capacity->Valid=TRUE;
 return EFI_SUCCESS;
}
EFI_STATUS
BkyUfsBuildRead (CONST BKY_UFS_CAPACITY *Capacity, UINT64 Lba, UINT32 Blocks,
 UINTN BufferSize, UINT8 Cdb[16], UINT8 *CdbLength, UINTN *TransferBytes)
{
 UINTN Bytes;
 if (Capacity==NULL || Cdb==NULL || CdbLength==NULL || TransferBytes==NULL) { return EFI_INVALID_PARAMETER; }
 *CdbLength=0;*TransferBytes=0;ZeroMem(Cdb,16);
 if (!Capacity->Valid || Capacity->BlockSize<512 || Capacity->BlockSize>65536 ||
     (Capacity->BlockSize&(Capacity->BlockSize-1))!=0) { return EFI_NOT_READY; }
 if (Blocks==0 || Lba>Capacity->LastBlock || (UINT64)Blocks-1 > Capacity->LastBlock-Lba) { return EFI_INVALID_PARAMETER; }
 if (Blocks>MAX_UINTN/Capacity->BlockSize) { return EFI_BAD_BUFFER_SIZE; }
 Bytes=(UINTN)Blocks*Capacity->BlockSize;
 if (BufferSize<Bytes) { return EFI_BAD_BUFFER_SIZE; }
 if (Lba<=MAX_UINT32 && (UINT64)Blocks-1<=MAX_UINT32-Lba && Blocks<=MAX_UINT16) {
   Cdb[0]=0x28;WriteBe(Cdb+2,4,Lba);WriteBe(Cdb+7,2,Blocks);*CdbLength=10;
 } else {
   Cdb[0]=0x88;WriteBe(Cdb+2,8,Lba);WriteBe(Cdb+10,4,Blocks);*CdbLength=16;
 }
 *TransferBytes=Bytes;
 return EFI_SUCCESS;
}

EFI_STATUS
BkyUfsBuildNop (EFI_PHYSICAL_ADDRESS CommandDma, UINT8 Tag,
 UTP_TRD *Descriptor, UINT8 *Command, UINTN CommandSize)
{
 if (Descriptor==NULL || Command==NULL) { return EFI_INVALID_PARAMETER; }
 if (CommandSize<64 || (CommandDma&127)!=0 || CommandDma==0 || CommandDma>MAX_UINT64-63) { return EFI_BAD_BUFFER_SIZE; }
 ZeroMem(Descriptor,sizeof(*Descriptor));ZeroMem(Command,64);
 Descriptor->Int=UFS_INTERRUPT_COMMAND;Descriptor->Ct=UFS_STORAGE_COMMAND_TYPE;
 Descriptor->Ocs=UFS_HC_TRD_OCS_INIT_VALUE;
 Descriptor->UcdBa=(UINT32)(CommandDma>>7);Descriptor->UcdBaU=(UINT32)(CommandDma>>32);
 Descriptor->RuO=8;Descriptor->RuL=8;Command[3]=Tag;
 return EFI_SUCCESS;
}
EFI_STATUS
BkyUfsValidateNop (CONST UTP_TRD *Descriptor, CONST UINT8 *Command,
 UINTN CommandSize, UINT8 Tag)
{
 CONST UINT8 *Response;
 if (Descriptor==NULL || Command==NULL) { return EFI_INVALID_PARAMETER; }
 if (CommandSize<64 || Descriptor->RuO!=8 || Descriptor->RuL!=8) { return EFI_BAD_BUFFER_SIZE; }
 if (Descriptor->Ocs==UFS_HC_TRD_OCS_INIT_VALUE) { return EFI_NOT_READY; }
 if (Descriptor->Ocs!=0) { return EFI_DEVICE_ERROR; }
 Response=Command+32;
 // A cleared/all-zero response is not a successful NOP IN. Validate type,
 // echoed tag, response and segment lengths, not merely the response byte.
 if (Response[0]!=0x20 || Response[3]!=Tag || Response[6]!=0 ||
     Response[8]!=0 || Response[10]!=0 || Response[11]!=0) { return EFI_PROTOCOL_ERROR; }
 return EFI_SUCCESS;
}

EFI_STATUS
BkyUfsBuildProbe (EFI_PHYSICAL_ADDRESS CommandDma, EFI_PHYSICAL_ADDRESS DataDma,
 BOOLEAN Gpt, UINT8 Tag, UTP_TRD *D, UINT8 *Command, UINTN Size)
{
 UTP_TR_PRD *Prd;
 UINT32 Bytes=Gpt ? 4096:32;
 if(D==NULL || Command==NULL) { return EFI_INVALID_PARAMETER; }
 if(Size<144 || CommandDma==0 || (CommandDma&127)!=0 || DataDma==0 ||
    (DataDma&4095)!=0 || DataDma>MAX_UINT64-4095 || CommandDma>MAX_UINT64-143) {
   return EFI_BAD_BUFFER_SIZE;
 }
 ZeroMem(D,sizeof(*D));ZeroMem(Command,144);
 D->Ct=1;D->Int=1;D->Dd=UfsDataIn;D->Ocs=15;
 D->UcdBa=(UINT32)(CommandDma>>7);D->UcdBaU=(UINT32)(CommandDma>>32);
 D->RuO=8;D->RuL=16;D->PrdtO=32;D->PrdtL=1;
 Command[0]=1;Command[1]=0x40;Command[2]=3;Command[3]=Tag;
 WriteBe(Command+12,4,Bytes);
 if(Gpt) { Command[16]=0x28;Command[21]=1;Command[24]=1; }
 else { Command[16]=0x9e;Command[17]=0x10;Command[29]=32; }
 Prd=(UTP_TR_PRD *)(VOID *)(Command+128);
 Prd->DbAddr=(UINT32)(DataDma>>2);Prd->DbAddrU=(UINT32)(DataDma>>32);
 Prd->DbCount=Bytes-1;
 return EFI_SUCCESS;
}
EFI_STATUS
BkyUfsValidateProbe (CONST UTP_TRD *D, CONST UINT8 *Command, UINTN Size, UINT8 Tag)
{
 CONST UINT8 *R;
 if(D==NULL || Command==NULL) { return EFI_INVALID_PARAMETER; }
 if(Size<144 || D->RuO!=8 || D->RuL!=16 || D->PrdtO!=32 || D->PrdtL!=1) { return EFI_BAD_BUFFER_SIZE; }
 if(D->Ocs==15) { return EFI_NOT_READY; }
 if(D->Ocs!=0) { return EFI_DEVICE_ERROR; }
 R=Command+32;
 if(R[0]!=0x21 || R[2]!=3 || R[3]!=Tag || R[6]!=0 || R[8]!=0) { return EFI_PROTOCOL_ERROR; }
 // Reject CHECK CONDITION/UNIT ATTENTION and any under/overflow/residual.
 // Caller logs raw sense and stops; no silent retries of changed commands.
 if(R[7]!=0) { return EFI_DEVICE_ERROR; }
 if(R[1]!=0 || R[10]!=0 || R[11]!=0 || ReadBe(R+12,4)!=0 || R[32]!=0 || R[33]!=0) {
   return EFI_PROTOCOL_ERROR;
 }
 return EFI_SUCCESS;
}

EFI_STATUS BkyUfsBuildBlockRead (EFI_PHYSICAL_ADDRESS CommandDma, EFI_PHYSICAL_ADDRESS DataDma,
 UINT64 Lba, UINT8 Tag, UTP_TRD *D, UINT8 *Command, UINTN Size)
{
 EFI_STATUS Status;
 if(Lba>125014015) { return EFI_INVALID_PARAMETER; }
 Status=BkyUfsBuildProbe(CommandDma,DataDma,TRUE,Tag,D,Command,Size);
 if(EFI_ERROR(Status)) { return Status; }
 WriteBe(Command+18,4,Lba);
 return EFI_SUCCESS;
}
