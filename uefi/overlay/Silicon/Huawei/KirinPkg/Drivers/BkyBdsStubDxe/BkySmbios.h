/* Public release: replace synthetic identity values with target configuration. */
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IndustryStandard/SmBios.h>
#include <Protocol/Smbios.h>

// Public synthetic identity; configure identifiers for the target device.
STATIC EFI_STATUS
BkyAddSmbios(EFI_SMBIOS_PROTOCOL *Smbios, VOID *Table, UINT8 Type,
             UINT8 Length, CONST CHAR8 *CONST *Strings, UINTN Count)
{
  UINT8 Record[512]; UINTN I, Used=Length; EFI_SMBIOS_HANDLE Handle=(EFI_SMBIOS_HANDLE)(0x1630+Type);
  EFI_SMBIOS_TABLE_HEADER *Header=(VOID *)Record;
  ZeroMem(Record,sizeof(Record)); CopyMem(Record,Table,Length);
  Header->Type=Type; Header->Length=Length; Header->Handle=Handle;
  for(I=0;I<Count;I++) {
    UINTN Size=AsciiStrSize(Strings[I]);
    if(Size<=1 || Size>sizeof(Record)-Used-1) { return EFI_BAD_BUFFER_SIZE; }
    CopyMem(Record+Used,Strings[I],Size); Used+=Size;
  }
  return Smbios->Add(Smbios,NULL,&Handle,Header);
}

STATIC EFI_STATUS BkyInstallSmbios(VOID)
{
  EFI_SMBIOS_PROTOCOL *Smbios; EFI_STATUS Status;
  SMBIOS_TABLE_TYPE0 Bios; SMBIOS_TABLE_TYPE1 System;
  SMBIOS_TABLE_TYPE2 Board; SMBIOS_TABLE_TYPE3 Chassis; SMBIOS_TABLE_TYPE4 Cpu;
  STATIC CONST EFI_GUID Uuid={0x1afd652e,0xdbef,0x51ba,{0x8b,0xe7,0xe8,0xcf,0x1b,0xca,0x5a,0x72}};
  STATIC CONST CHAR8 *CONST BiosStrings[]={"Project Silicium","BKY v164","11/11/2026"};
  STATIC CONST CHAR8 *CONST SystemStrings[]={"Huawei","MatePad Air 2024","BKY-W20N","PUBLIC-TEST-ONLY","MatePad_Air_2024_BKY-W20N","MatePad"};
  STATIC CONST CHAR8 *CONST BoardStrings[]={"Huawei","BKY-W20N","Engineering"};
  STATIC CONST CHAR8 *CONST ChassisStrings[]={"Huawei"};
  STATIC CONST CHAR8 *CONST CpuStrings[]={"SoC","HiSilicon","HiSilicon Kirin T90","KirinT90"};
  Status=gBS->LocateProtocol(&gEfiSmbiosProtocolGuid,NULL,(VOID **)&Smbios);
  if(EFI_ERROR(Status)) { return Status; }
  ZeroMem(&Bios,sizeof(Bios)); Bios.Vendor=1; Bios.BiosVersion=2;
  Bios.BiosReleaseDate=3; Bios.BiosSize=31;
  Bios.BIOSCharacteristicsExtensionBytes[0]=1; // ACPI supported.
  Bios.BIOSCharacteristicsExtensionBytes[1]=8; // UEFI supported.
  Bios.SystemBiosMajorRelease=0; Bios.SystemBiosMinorRelease=164;
  Bios.EmbeddedControllerFirmwareMajorRelease=0xff; Bios.EmbeddedControllerFirmwareMinorRelease=0xff;
  Status=BkyAddSmbios(Smbios,&Bios,0,sizeof(Bios),BiosStrings,ARRAY_SIZE(BiosStrings));
  if(EFI_ERROR(Status)) { return Status; }
  ZeroMem(&System,sizeof(System)); System.Manufacturer=1; System.ProductName=2;
  System.Version=3; System.SerialNumber=4; System.Uuid=Uuid;
  System.WakeUpType=SystemWakeupTypePowerSwitch; System.SKUNumber=5; System.Family=6;
  Status=BkyAddSmbios(Smbios,&System,1,sizeof(System),SystemStrings,ARRAY_SIZE(SystemStrings));
  if(EFI_ERROR(Status)) { return Status; }
  ZeroMem(&Board,sizeof(Board)); Board.Manufacturer=1; Board.ProductName=2; Board.Version=3;
  Board.BoardType=0x0a; // Motherboard; no invented serial/cache identifiers.
  Board.ChassisHandle=0x1633;
  Status=BkyAddSmbios(Smbios,&Board,2,OFFSET_OF(SMBIOS_TABLE_TYPE2,ContainedObjectHandles),BoardStrings,ARRAY_SIZE(BoardStrings));
  if(EFI_ERROR(Status)) { return Status; }
  ZeroMem(&Chassis,sizeof(Chassis)); Chassis.Manufacturer=1; Chassis.Type=0x1e; // Tablet.
  Chassis.BootupState=3; Chassis.PowerSupplyState=3; Chassis.ThermalState=3; Chassis.SecurityStatus=3;
  Status=BkyAddSmbios(Smbios,&Chassis,3,OFFSET_OF(SMBIOS_TABLE_TYPE3,ContainedElements),ChassisStrings,ARRAY_SIZE(ChassisStrings));
  if(EFI_ERROR(Status)) { return Status; }
  ZeroMem(&Cpu,sizeof(Cpu)); Cpu.Socket=1; Cpu.ProcessorType=3; Cpu.ProcessorFamily=0xfe;
  Cpu.ProcessorManufacturer=2; Cpu.ProcessorVersion=3; Cpu.PartNumber=4;
  Cpu.Status=0x41; Cpu.ProcessorUpgrade=6; Cpu.ProcessorFamily2=0x101; // ARMv8.
  Cpu.L1CacheHandle=Cpu.L2CacheHandle=Cpu.L3CacheHandle=0xffff;
  Cpu.CoreCount=Cpu.EnabledCoreCount=Cpu.CoreCount2=Cpu.EnabledCoreCount2=8;
  Cpu.ThreadCount=Cpu.ThreadCount2=Cpu.ThreadEnabled=12;
  Cpu.ProcessorCharacteristics=0x3c; // 64 bit, multicore, SMT, execute protection.
  Status=BkyAddSmbios(Smbios,&Cpu,4,sizeof(Cpu),CpuStrings,ARRAY_SIZE(CpuStrings));
  DEBUG((DEBUG_WARN,"Public synthetic SMBIOS status=%r uuid=%g\n",Status,&Uuid));
  return Status;
}
