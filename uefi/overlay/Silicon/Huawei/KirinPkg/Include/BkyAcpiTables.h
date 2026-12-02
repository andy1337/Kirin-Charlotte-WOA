// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_ACPI_TABLES_H_
#define BKY_ACPI_TABLES_H_
#include <Uefi.h>
#include <IndustryStandard/Acpi63.h>
#include <Library/BaseMemoryLib.h>
#pragma pack(push,1)
typedef struct {
 EFI_ACPI_6_3_MULTIPLE_APIC_DESCRIPTION_TABLE_HEADER Header;
 EFI_ACPI_6_3_GIC_STRUCTURE Cpu[12];
 EFI_ACPI_6_3_GIC_DISTRIBUTOR_STRUCTURE Distributor;
 EFI_ACPI_6_3_GICR_STRUCTURE Redistributor;
} BKY_MADT;
// Experimental Windows KDNET EEM descriptor. OEM selector 5 selects the
// Synopsys miniport in the supplied Microsoft kd_8003_5143.dll.
// FIX2 contains zero board-specific MMIO fixups: never copy Qualcomm PHY writes.
typedef struct {
 EFI_ACPI_DESCRIPTION_HEADER Header;
 UINT32 InfoOffset,InfoCount;
 UINT8 Revision;
 UINT16 Length;
 UINT8 RegisterCount;
 UINT16 NameLength,NameOffset,OemLength,OemOffset,PortType,PortSubtype,Reserved,BaseOffset,SizeOffset;
 EFI_ACPI_6_3_GENERIC_ADDRESS_STRUCTURE Base;
 UINT32 AddressSize;
 CHAR8 Name[2];
 UINT32 Miniport,FixSignature,FixCount;
} BKY_DBG2;
#pragma pack(pop)
STATIC VOID BkyAcpiHeader(EFI_ACPI_DESCRIPTION_HEADER *H,UINT32 Sig,UINT32 Length,UINT8 Rev)
{
 H->Signature=Sig;H->Length=Length;H->Revision=Rev;
 CopyMem(H->OemId,"HUAWEI",6);CopyMem(&H->OemTableId,"BKYT90  ",8);
 H->OemRevision=1;H->CreatorId=SIGNATURE_32('B','K','Y',' ');H->CreatorRevision=1;
}
STATIC VOID BkyAcpiChecksum(EFI_ACPI_DESCRIPTION_HEADER *H)
{
 UINTN I;UINT8 Sum=0;
 H->Checksum=0;for(I=0;I<H->Length;I++) { Sum=(UINT8)(Sum+((UINT8 *)H)[I]); }
 H->Checksum=(UINT8)(0-Sum);
}
STATIC VOID BkyBuildDbg2(BKY_DBG2 *D)
{
 ZeroMem(D,sizeof(*D));
 BkyAcpiHeader(&D->Header,SIGNATURE_32('D','B','G','2'),sizeof(*D),0);
 D->InfoOffset=44;D->InfoCount=1;D->Revision=1;
 D->Length=sizeof(*D)-44;D->RegisterCount=1;
 D->NameLength=2;D->NameOffset=38;D->OemLength=12;D->OemOffset=40;
 D->PortType=0x8003;D->PortSubtype=0x5143;D->BaseOffset=22;D->SizeOffset=34;
 D->Base.AddressSpaceId=0;D->Base.RegisterBitWidth=32;D->Base.AccessSize=3;
 D->Base.Address=0xEFC00000;D->AddressSize=0x100000;D->Name[0]='.';
 D->Miniport=5;D->FixSignature=SIGNATURE_32('2','X','I','F');D->FixCount=0;
 BkyAcpiChecksum(&D->Header);
}
STATIC VOID BkyBuildAcpi(EFI_ACPI_6_3_FIXED_ACPI_DESCRIPTION_TABLE *F,BKY_MADT *M,EFI_ACPI_6_3_GENERIC_TIMER_DESCRIPTION_TABLE *G)
{
 UINTN I;
 CONST UINT64 Mpidrs[]={0,0x100,0x200,0x300,0x400,0x401,0x500,0x501,0x600,0x601,0x700,0x701};
 ZeroMem(F,sizeof(*F));ZeroMem(M,sizeof(*M));ZeroMem(G,sizeof(*G));
 BkyAcpiHeader(&F->Header,SIGNATURE_32('F','A','C','P'),sizeof(*F),6);
 F->MinorVersion=3;F->PreferredPmProfile=EFI_ACPI_6_3_PM_PROFILE_TABLET;
 F->Flags=EFI_ACPI_6_3_HW_REDUCED_ACPI;
 F->ArmBootArch=EFI_ACPI_6_3_ARM_PSCI_COMPLIANT|EFI_ACPI_6_3_ARM_PSCI_USE_HVC;
 BkyAcpiHeader(&M->Header.Header,SIGNATURE_32('A','P','I','C'),sizeof(*M),5);
 for(I=0;I<12;I++) {
   M->Cpu[I].Type=0x0B;M->Cpu[I].Length=sizeof(M->Cpu[I]);
   M->Cpu[I].CPUInterfaceNumber=(UINT32)I;M->Cpu[I].AcpiProcessorUid=(UINT32)I;
   M->Cpu[I].Flags=EFI_ACPI_6_3_GIC_ENABLED;M->Cpu[I].MPIDR=Mpidrs[I];
   M->Cpu[I].VGICMaintenanceInterrupt=25;
 }
 M->Distributor.Type=0x0C;M->Distributor.Length=sizeof(M->Distributor);
 M->Distributor.PhysicalBaseAddress=0xFF000000;M->Distributor.GicVersion=3;
 M->Redistributor.Type=0x0E;M->Redistributor.Length=sizeof(M->Redistributor);
 M->Redistributor.DiscoveryRangeBaseAddress=0xFF040000;M->Redistributor.DiscoveryRangeLength=0x180000;
 BkyAcpiHeader(&G->Header,SIGNATURE_32('G','T','D','T'),sizeof(*G),3);
 G->CntControlBasePhysicalAddress=MAX_UINT64;G->CntReadBasePhysicalAddress=MAX_UINT64;
 G->SecurePL1TimerGSIV=29;G->NonSecurePL1TimerGSIV=30;G->VirtualTimerGSIV=27;G->NonSecurePL2TimerGSIV=26;
 // DT PPIs are level-low. arm,no-tick-in-suspend means no AlwaysOn claim.
 G->SecurePL1TimerFlags=2;G->NonSecurePL1TimerFlags=2;G->VirtualTimerFlags=2;G->NonSecurePL2TimerFlags=2;
 BkyAcpiChecksum(&F->Header);BkyAcpiChecksum(&M->Header.Header);BkyAcpiChecksum(&G->Header);
}
#endif
