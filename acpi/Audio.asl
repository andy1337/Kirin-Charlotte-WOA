// SPDX-License-Identifier: BSD-2-Clause-Patent
// BKY HiFi transport resources. Staged: not installed by firmware yet.
DefinitionBlock ("", "SSDT", 2, "HUAWEI", "BKYAUDIO", 1)
{
 Scope (\_SB)
 {
  Device (HIFI)
  {
   Name (_HID, "BKY0009")
   Name (_UID, Zero)
   Name (_STA, 0x0F)
   Name (_CRS, ResourceTemplate ()
   {
    // HiIPCV230, live DT ipc@FF870000.
    Memory32Fixed (ReadWrite, 0xFF870000, 0x10000)
    // The no-map HiFi data window, owned by the trusted DSP protocol.
    Memory32Fixed (ReadWrite, 0x2F080000, 0x580000)
    // HiFi RX mailbox-2: GIC SPI 0x1BA + 32 = GSI 474.
    Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) {474}
   })
  }
 }
}
