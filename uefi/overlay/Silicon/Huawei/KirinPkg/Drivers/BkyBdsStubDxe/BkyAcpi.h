// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <PiDxe.h>
#include <Protocol/AcpiTable.h>
#include <Guid/Acpi.h>
#include <BkyAcpiTables.h>
#include <Library/ArmHvcLib.h>
#include <Library/ArmSmcLib.h>
#include <Library/DxeServicesTableLib.h>
#include "BkyDsdt.inc"
#include "BkyBluetoothSsdt.inc"
#include "BkyWifiSsdt.inc"
#include "BkyWifiDmaSsdt.inc"
#include "BkyBatterySsdt.inc"
#include "BkyPowerBusSsdt.inc"
#include "BkyAudioSsdt.inc"
// Consumed only at the boot-time Windows handoff. A successful PSCI
// SYSTEM_OFF capability query keeps the native kernel path unchanged.
STATIC BOOLEAN mBkyPowerRuntimeMapReady;
STATIC BOOLEAN mBkyResetRuntimeMapReady;
STATIC UINT32 mBkyPsciOffFeatures;
STATIC BOOLEAN mBkyPsciSmcResetSupported;
STATIC UINT8 BkyAcpiByteSum(CONST VOID *Buffer,UINTN Size)
{
 CONST UINT8 *P=Buffer;UINT8 Sum=0;UINTN I;
 for(I=0;I<Size;I++) { Sum=(UINT8)(Sum+P[I]); }return Sum;
}
STATIC VOID BkyCheckPublishedAcpi(VOID)
{
 UINTN I,J;
 for(I=0;I<gST->NumberOfTableEntries;I++) {
   EFI_ACPI_6_3_ROOT_SYSTEM_DESCRIPTION_POINTER *R;
   EFI_ACPI_DESCRIPTION_HEADER *X;
   if(!CompareGuid(&gST->ConfigurationTable[I].VendorGuid,&gEfiAcpi20TableGuid)) { continue; }
   R=gST->ConfigurationTable[I].VendorTable;
   if(R->Revision<2 || R->Length!=sizeof(*R) || BkyAcpiByteSum(R,20)!=0 || BkyAcpiByteSum(R,R->Length)!=0) {
     DEBUG((DEBUG_WARN,"BKY ACPI root validation FAILED\n"));return;
   }
   X=(VOID *)(UINTN)R->XsdtAddress;
   if(X==NULL || X->Signature!=SIGNATURE_32('X','S','D','T') || X->Length<36 || X->Length>4096 || (X->Length-36)%8!=0 || BkyAcpiByteSum(X,X->Length)!=0) {
     DEBUG((DEBUG_WARN,"BKY ACPI XSDT validation FAILED\n"));return;
   }
   DEBUG((DEBUG_WARN,"BKY ACPI roots: RSDP=%p XSDT=%p checksum=valid entries=%u\n",R,X,(X->Length-36)/8));
   for(J=36;J<X->Length;J+=8) {
     UINT64 Address;EFI_ACPI_DESCRIPTION_HEADER *H;
     CopyMem(&Address,(UINT8 *)X+J,8);H=(VOID *)(UINTN)Address;
     if(H==NULL || H->Length<36 || H->Length>65536 || BkyAcpiByteSum(H,H->Length)!=0) { DEBUG((DEBUG_WARN,"BKY ACPI published table checksum FAILED\n"));return; }
     DEBUG((DEBUG_WARN,"BKY ACPI published: sig=%c%c%c%c length=%u checksum=valid\n",((CHAR8 *)H)[0],((CHAR8 *)H)[1],((CHAR8 *)H)[2],((CHAR8 *)H)[3],H->Length));
     if(H->Signature==SIGNATURE_32('F','A','C','P')) {
       EFI_ACPI_6_3_FIXED_ACPI_DESCRIPTION_TABLE *F=(VOID *)H;
       EFI_ACPI_DESCRIPTION_HEADER *D=(VOID *)(UINTN)F->XDsdt;
       DEBUG((DEBUG_WARN,"BKY ACPI DSDT link: address=%Lx length=%u checksum-valid=%u\n",F->XDsdt,D==NULL?0:D->Length,D!=NULL && D->Length>=36 && D->Length<65536 && BkyAcpiByteSum(D,D->Length)==0));
     }
   }
   return;
 }
 DEBUG((DEBUG_WARN,"BKY ACPI no published ACPI2 configuration entry\n"));
}
STATIC VOID BkyInstallAcpi(VOID)
{
 EFI_ACPI_TABLE_PROTOCOL *Acpi;
 EFI_ACPI_6_3_FIXED_ACPI_DESCRIPTION_TABLE F;
 BKY_MADT M;
 BKY_DBG2 D;
 EFI_ACPI_6_3_GENERIC_TIMER_DESCRIPTION_TABLE G;
 EFI_STATUS Status;
 ARM_HVC_ARGS Args;
 UINT32 PsciVersion;
 UINTN Key,I;
 VOID *Tables[5];UINTN Sizes[5];
 // Observe the runtime reset library's map registration without changing
 // power state. GPIO176(pin16) and touch CS(pin17) share this mapped bank.
 {
   CONST UINT64 Pages[]={0xFB21B000,0xFB22A000,0xFB210000};
   mBkyPowerRuntimeMapReady=TRUE;
   mBkyResetRuntimeMapReady=TRUE;
   for(I=0;I<ARRAY_SIZE(Pages);I++) {
     EFI_GCD_MEMORY_SPACE_DESCRIPTOR Region;
     Status=gDS->GetMemorySpaceDescriptor(Pages[I],&Region);
     if(!EFI_ERROR(Status)) {
       if(Region.GcdMemoryType!=EfiGcdMemoryTypeMemoryMappedIo ||
          Region.BaseAddress>Pages[I] || Region.Length<EFI_PAGE_SIZE ||
          Pages[I]-Region.BaseAddress>Region.Length-EFI_PAGE_SIZE ||
          (Region.Attributes&(EFI_MEMORY_UC|EFI_MEMORY_RUNTIME))!=
                            (EFI_MEMORY_UC|EFI_MEMORY_RUNTIME)) {
         mBkyResetRuntimeMapReady=FALSE;
         if(I<2) mBkyPowerRuntimeMapReady=FALSE;
       }
       BkyPlatformTrace("BKY POWER runtime map: page=%Lx type=%u attributes=%Lx runtime=%u\n",Pages[I],Region.GcdMemoryType,Region.Attributes,(Region.Attributes&EFI_MEMORY_RUNTIME)!=0);
     } else {
       mBkyResetRuntimeMapReady=FALSE;
       if(I<2) mBkyPowerRuntimeMapReady=FALSE;
       BkyPlatformTrace("BKY POWER runtime map: page=%Lx status=%r\n",Pages[I],Status);
     }
   }
   BkyPlatformTrace("BKY POWER inherited read-only: protect=%08x pin16-control=%08x pin17-control=%08x source=%08x\n",MmioRead32(0xFB21B31C),MmioRead32(0xFB22A048),MmioRead32(0xFB22A04C),MmioRead32(0xFB22A0DC));
 }
 ZeroMem(&Args,sizeof(Args));Args.Arg0=0x84000000;
 DEBUG((DEBUG_WARN,"BKY PSCI query begin: HVC VERSION only; no CPU_ON/reset\n"));
 ArmCallHvc(&Args);PsciVersion=(UINT32)Args.Arg0;
 DEBUG((DEBUG_WARN,"BKY PSCI version: %08x\n",PsciVersion));
 if(PsciVersion<2 || (PsciVersion&0x80000000)!=0) {
   DEBUG((DEBUG_WARN,"BKY ACPI publication skipped: PSCI0.2+ not established\n"));return;
 }
 if(PsciVersion>=0x10000) {
   ZeroMem(&Args,sizeof(Args));Args.Arg0=0x8400000A;Args.Arg1=0xC4000003;
   ArmCallHvc(&Args);DEBUG((DEBUG_WARN,"BKY PSCI CPU_ON64 feature query: result=%Lx; CPUs not started\n",(UINT64)Args.Arg0));
   CONST UINT32 PowerFunctions[]={0x84000008,0x84000009,0xC4000012};
   for(I=0;I<ARRAY_SIZE(PowerFunctions);I++) {
     ZeroMem(&Args,sizeof(Args));Args.Arg0=0x8400000A;Args.Arg1=PowerFunctions[I];
     ArmCallHvc(&Args);
     if(PowerFunctions[I]==0x84000008) { mBkyPsciOffFeatures=(UINT32)Args.Arg0; }
     BkyPlatformTrace("BKY PSCI power FEATURES: function=%08x result=%Lx; query only, no transition\n",PowerFunctions[I],(UINT64)Args.Arg0);
   }
 }
 // Native CONFIG_DFX_PSCI_RESET uses SMC for system reset, while the actual
 // DT selects HVC for CPU PSCI. Compare standard capability queries only;
 // never call SYSTEM_OFF/RESET to discover a conduit.
 {
   ARM_SMC_ARGS Smc; UINT32 Version;
   ZeroMem(&Smc,sizeof(Smc));Smc.Arg0=0x84000000;
   ArmCallSmc(&Smc);Version=(UINT32)Smc.Arg0;
   BkyPlatformTrace("BKY PSCI SMC VERSION: result=%08x; query only\n",Version);
   if(Version>=0x10000 && (Version&0x80000000)==0) {
     CONST UINT32 Functions[]={0x84000008,0x84000009,0xC4000012};
     for(I=0;I<ARRAY_SIZE(Functions);I++) {
       ZeroMem(&Smc,sizeof(Smc));Smc.Arg0=0x8400000A;Smc.Arg1=Functions[I];
       ArmCallSmc(&Smc);
       if(Functions[I]==0x84000009) { mBkyPsciSmcResetSupported=Smc.Arg0==0; }
       BkyPlatformTrace("BKY PSCI SMC FEATURES: function=%08x result=%Lx; query only\n",Functions[I],(UINT64)Smc.Arg0);
     }
   }
 }
 Status=gBS->LocateProtocol(&gEfiAcpiTableProtocolGuid,NULL,(VOID **)&Acpi);
 DEBUG((DEBUG_WARN,"BKY ACPI protocol: %r\n",Status));if(EFI_ERROR(Status)) { return; }
 BkyBuildAcpi(&F,&M,&G);BkyBuildDbg2(&D);
 Tables[0]=(VOID *)mBkyDsdt;Sizes[0]=sizeof(mBkyDsdt);Tables[1]=&F;Sizes[1]=sizeof(F);
 Tables[2]=&M;Sizes[2]=sizeof(M);Tables[3]=&G;Sizes[3]=sizeof(G);
 Tables[4]=&D;Sizes[4]=sizeof(D);
 for(I=0;I<5;I++) {
   EFI_ACPI_DESCRIPTION_HEADER *H=Tables[I];
   Key=0;Status=Acpi->InstallAcpiTable(Acpi,Tables[I],Sizes[I],&Key);
   DEBUG((DEBUG_WARN,"BKY ACPI install: sig=%c%c%c%c length=%u status=%r key=%Lu\n",
     ((CHAR8 *)&H->Signature)[0],((CHAR8 *)&H->Signature)[1],((CHAR8 *)&H->Signature)[2],((CHAR8 *)&H->Signature)[3],H->Length,Status,(UINT64)Key));
   if(EFI_ERROR(Status)) { return; }
 }
 if(mBkyBluetoothReady) {
   Key=0;Status=Acpi->InstallAcpiTable(Acpi,(VOID *)mBkyBluetoothSsdt,sizeof(mBkyBluetoothSsdt),&Key);
   DEBUG((DEBUG_WARN,"BKY ACPI Bluetooth UART4 ready SSDT: status=%r key=%Lu\n",Status,(UINT64)Key));
   if(EFI_ERROR(Status)) { return; }
 }
 if(mBkyWifiReady) {
   if(mBkyWifiDmaReady) {
     UINTN Found=0;
     for(UINTN Pos=sizeof(EFI_ACPI_DESCRIPTION_HEADER);Pos+4<=sizeof(mBkyWifiDmaSsdt);Pos++) {
       if(ReadUnaligned32((UINT32 *)(mBkyWifiDmaSsdt+Pos))==0xDEADA000) {
         WriteUnaligned32((UINT32 *)(mBkyWifiDmaSsdt+Pos),(UINT32)mBkyWifiDmaPool);Found++;
       }
     }
     if(Found!=1 || mBkyWifiDmaPool>0xffffffff || !mBkyWifiDmaPool) {
       DEBUG((DEBUG_ERROR,"BKY ACPI DMA pool patch failed matches=%Lu\n",(UINT64)Found));return;
     }
     mBkyWifiDmaSsdt[9]=0;mBkyWifiDmaSsdt[9]=(UINT8)(0-BkyAcpiByteSum(mBkyWifiDmaSsdt,sizeof(mBkyWifiDmaSsdt)));
     Key=0;Status=Acpi->InstallAcpiTable(Acpi,mBkyWifiDmaSsdt,sizeof(mBkyWifiDmaSsdt),&Key);
     DEBUG((DEBUG_WARN,"BKY ACPI v107 Wi-Fi protected DMA pool=%Lx bytes=100000 status=%r\n",mBkyWifiDmaPool,Status));
   } else {
     Key=0;Status=Acpi->InstallAcpiTable(Acpi,(VOID *)mBkyWifiSsdt,sizeof(mBkyWifiSsdt),&Key);
   }
   DEBUG((DEBUG_WARN,"BKY ACPI Wi-Fi retained PCIe SSDT: status=%r key=%Lu\n",Status,(UINT64)Key));
   if(EFI_ERROR(Status)) { return; }
 }
 Key=0;Status=Acpi->InstallAcpiTable(Acpi,(VOID *)mBkyBatterySsdt,sizeof(mBkyBatterySsdt),&Key);
 DEBUG((DEBUG_WARN,"BKY ACPI battery telemetry SSDT BKY0007: status=%r key=%Lu\n",Status,(UINT64)Key));
 if(EFI_ERROR(Status)) { return; }
 Key=0;Status=Acpi->InstallAcpiTable(Acpi,(VOID *)mBkyPowerBusSsdt,sizeof(mBkyPowerBusSsdt),&Key);
 DEBUG((DEBUG_WARN,"BKY ACPI read-only power/sensor bus SSDT BKY0008: status=%r key=%Lu\n",Status,(UINT64)Key));
 if(EFI_ERROR(Status)) { return; }
 Key=0;Status=Acpi->InstallAcpiTable(Acpi,(VOID *)mBkyAudioSsdt,sizeof(mBkyAudioSsdt),&Key);
 DEBUG((DEBUG_WARN,"BKY ACPI HiFi transport SSDT BKY0009: status=%r key=%Lu\n",Status,(UINT64)Key));
 if(EFI_ERROR(Status)) { return; }
 if(mBkyBootUfsPolicy!=NULL) {
   Key=0;Status=Acpi->InstallAcpiTable(Acpi,mBkyBootUfsPolicy,BKY_POLICY_BYTES,&Key);
   DEBUG((DEBUG_WARN,"BKY ACPI install: sig=BKPT length=%u status=%r key=%Lu\n",BKY_POLICY_BYTES,Status,(UINT64)Key));
   if(EFI_ERROR(Status)) { return; }
 }
 BkyCheckPublishedAcpi();
 DEBUG((DEBUG_WARN,"BKY ACPI baseline ready: CPU=12 GICv3=FF000000/FF040000 PSCI=HVC timers=29/30/27/26; OS not tested\n"));
}
