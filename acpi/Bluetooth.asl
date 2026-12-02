// Installed only after real cold-start calibration and HCI queries succeed.
DefinitionBlock ("", "SSDT", 2, "HUAWEI", "BKYBT   ", 1)
{
 Scope (\_SB)
 {
  Device (BTH0)
  {
   Name (_HID, "BKY0004")
   Name (_UID, Zero)
   Name (_STA, 0x0F)
   Name (_CCA, Zero)
   Name (_CRS, ResourceTemplate ()
   {
    // Dedicated UART4 PIO. No shared GPIO bank or clock-provider claim.
    Memory32Fixed (ReadWrite, 0xFF881000, 0x1000)
   })
  }
 }
}
