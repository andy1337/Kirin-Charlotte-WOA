// SPDX-License-Identifier: BSD-2-Clause-Patent
// HI6421V900 board evidence: hi6421v900_coul.h + charlotte/pmic_interface.h.
// Boot-only telemetry. No gauge, ADC, reset-reason or charger register writes.
// The bus read itself necessarily writes the SPMI controller command register.
#include <Library/BkySpmiLib.h>
// pmic@0 is a node name, NOT its bus address. The actual main PMIC has
// slave_id=<9>, parsed by pmic_spmi.c:pmic_parse_dts(), on SPMI channel2.
#define BKY_BATTERY_SID 9
STATIC EFI_STATUS BkyBatteryRead24(BKY_SPMI *Spmi, UINT16 Register, UINT32 *Value)
{
  UINTN Attempt,I; UINT8 Byte[3],High; EFI_STATUS Status;
  for(Attempt=0;Attempt<3;Attempt++) {
    Status=BkySpmiRead8(Spmi,BKY_BATTERY_SID,(UINT16)(Register+2),&High);
    if(EFI_ERROR(Status)) return Status;
    for(I=0;I<3;I++) {
      Status=BkySpmiRead8(Spmi,BKY_BATTERY_SID,(UINT16)(Register+I),&Byte[I]);
      if(EFI_ERROR(Status)) return Status;
    }
    if(High==Byte[2]) {
      *Value=Byte[0]|((UINT32)Byte[1]<<8)|((UINT32)Byte[2]<<16);
      return EFI_SUCCESS;
    }
  }
  return EFI_NOT_READY;
}
STATIC VOID BkyBatteryProbe(VOID)
{
  BKY_SPMI Spmi; EFI_STATUS Status; EFI_TPL OldTpl;
  UINT8 Version=0,LastSoc=0; UINT32 Voltage=0,Current=0;
  BkySpmiInitialize(&Spmi,BkyRadioSpmiDelay); Spmi.Quiet=TRUE;
  OldTpl=gBS->RaiseTPL(TPL_NOTIFY);
  Status=BkySpmiRead8(&Spmi,BKY_BATTERY_SID,0,&Version);
  if(!EFI_ERROR(Status) && Version!=0x36) Status=EFI_UNSUPPORTED;
  if(!EFI_ERROR(Status)) Status=BkyBatteryRead24(&Spmi,0x403A,&Voltage);
  if(!EFI_ERROR(Status)) Status=BkyBatteryRead24(&Spmi,0x4037,&Current);
  if(!EFI_ERROR(Status)) Status=BkySpmiRead8(&Spmi,BKY_BATTERY_SID,0x0421,&LastSoc);
  gBS->RestoreTPL(OldTpl);
  BkyPlatformTrace("BKY BATTERY raw probe: status=%r sid=%u version=%02x vout24=%06x current24=%06x last-soc-register=%02x; boot snapshot only, not current SOC\n",Status,BKY_BATTERY_SID,Version,Voltage,Current,LastSoc);
  if (!EFI_ERROR(Status)) {
    UINT8 Reason=0,Keypoint=0;
    // Native get_reboot_reason/get_boot_keypoint read these ordinary scratch
    // registers; this does not acknowledge or change either record.
    OldTpl=gBS->RaiseTPL(TPL_NOTIFY);
    Status=BkySpmiRead8(&Spmi,BKY_BATTERY_SID,0x0428,&Reason);
    if(!EFI_ERROR(Status)) Status=BkySpmiRead8(&Spmi,BKY_BATTERY_SID,0x0429,&Keypoint);
    gBS->RestoreTPL(OldTpl);
    BkyPlatformTrace("BKY BOOTMODE PMIC read-only: status=%r sid=%u reason428=%02x keypoint429=%u; no reason/stage writes\n",Status,BKY_BATTERY_SID,Reason,Keypoint);
  }
  // Calibration, learned capacity and OCV state are still required before
  // exposing Windows _BST / miniport capacity. Never publish last-SOC as live.
}
