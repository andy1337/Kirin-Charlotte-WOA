// SPDX-License-Identifier: BSD-2-Clause-Patent
// Custom BatteryClass miniport identity. No fabricated ACPI _BIF/_BST data.
DefinitionBlock ("", "SSDT", 2, "HUAWEI", "BKYBATT ", 1)
{
 Scope (\_SB)
 {
  Device (BAT0)
  {
   Name (_HID, "BKY0007")
   Name (_UID, Zero)
   Name (_STA, 0x0F)
   Name (_CRS, ResourceTemplate ()
   {
    // SPMI channel2/SID9 read transactions; no battery-register writes.
    Memory32Fixed (ReadWrite, 0xFB210000, 0x1000)
   })
  }
 }
}
