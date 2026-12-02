// Native PCIe0 protected DMA ownership, after cold SMMU/TBU initialization.
DefinitionBlock ("", "SSDT", 2, "HUAWEI", "BKYWDMA ", 1)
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
    Memory32Fixed (ReadWrite, 0xF8800000, 0x800000)
    Memory32Fixed (ReadWrite, 0xF9000000, 0x4000)
    // Firmware patches this unique marker with the reserved 1MiB pool.
    Memory32Fixed (ReadWrite, 0xDEADA000, 0x100000)
    Memory32Fixed (ReadWrite, 0xEE200000, 0x60000)
    Memory32Fixed (ReadWrite, 0xEE080000, 0x2000)
    Memory32Fixed (ReadWrite, 0xEE264000, 0x1000)
    Memory32Fixed (ReadWrite, 0xF8000000, 0x1000)
    Memory32Fixed (ReadWrite, 0xF8400000, 0x1000)
   })
  }
 }
}
