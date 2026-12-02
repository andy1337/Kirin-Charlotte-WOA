// Publish only after native firmware/ROM/HOST_READY and explicit retention.
DefinitionBlock ("", "SSDT", 2, "HUAWEI", "BKYWIFI ", 1)
{
 Scope (\_SB)
 {
  Device (WIF0)
  {
   Name (_HID, "BKY0005")
   Name (_UID, Zero)
   Name (_STA, 0x0F)
   Name (_CCA, Zero)
   Name (_CRS, ResourceTemplate ()
   {
    // Firmware owns the running clocks/PHY. This transport owns only the
    // endpoint windows; no shared GPIO bank, DMA or interrupt claim.
    Memory32Fixed (ReadWrite, 0xF8800000, 0x800000)
    Memory32Fixed (ReadWrite, 0xF9000000, 0x4000)
   })
  }
 }
}
