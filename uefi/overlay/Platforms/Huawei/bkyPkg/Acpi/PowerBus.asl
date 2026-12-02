// SPDX-License-Identifier: BSD-2-Clause-Patent
// Platform bus candidate: I2C6 transport, read-only IOMCU observation.
DefinitionBlock ("", "SSDT", 2, "HUAWEI", "BKYPWR  ", 2)
{
 Scope (\_SB)
 {
  Device (PWR0)
  {
   Name (_HID, "BKY0008")
   Name (_UID, Zero)
   Name (_STA, 0x0F)
   Name (_CRS, ResourceTemplate ()
   {
    Memory32Fixed (ReadWrite, 0xFF88E000, 0x1000)
    Memory32Fixed (ReadWrite, 0xFFB85000, 0x1000)
    Memory32Fixed (ReadWrite, 0xFF810000, 0x1000)
    Memory32Fixed (ReadWrite, 0xFF811000, 0x1000)
    Memory32Fixed (ReadOnly, 0xFB219000, 0x1000)
    // DT no-map sensorhub-shmem + sensorhub-share-mem, contiguous.
    Memory32Fixed (ReadOnly, 0x10600000, 0xC0000)
    // Actual DT SPI359 +32, level/high. Connect before controller INT_MASK.
    Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) {391}
   })
  }
 }
}
