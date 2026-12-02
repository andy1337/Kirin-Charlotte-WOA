DefinitionBlock ("", "DSDT", 2, "HUAWEI", "BKYT90  ", 1)
{
 Scope (\_SB)
 {
  Device (C000) { Name (_HID, "ACPI0007") Name (_UID, 0) Name (_STA, 0x0F) }
  Device (C001) { Name (_HID, "ACPI0007") Name (_UID, 1) Name (_STA, 0x0F) }
  Device (C002) { Name (_HID, "ACPI0007") Name (_UID, 2) Name (_STA, 0x0F) }
  Device (C003) { Name (_HID, "ACPI0007") Name (_UID, 3) Name (_STA, 0x0F) }
  Device (C004) { Name (_HID, "ACPI0007") Name (_UID, 4) Name (_STA, 0x0F) }
  Device (C005) { Name (_HID, "ACPI0007") Name (_UID, 5) Name (_STA, 0x0F) }
  Device (C006) { Name (_HID, "ACPI0007") Name (_UID, 6) Name (_STA, 0x0F) }
  Device (C007) { Name (_HID, "ACPI0007") Name (_UID, 7) Name (_STA, 0x0F) }
  Device (C008) { Name (_HID, "ACPI0007") Name (_UID, 8) Name (_STA, 0x0F) }
  Device (C009) { Name (_HID, "ACPI0007") Name (_UID, 9) Name (_STA, 0x0F) }
  Device (C00A) { Name (_HID, "ACPI0007") Name (_UID, 10) Name (_STA, 0x0F) }
  Device (C00B) { Name (_HID, "ACPI0007") Name (_UID, 11) Name (_STA, 0x0F) }
  // The inherited linear scanout, not a programmable GPU. Keep HID/UID in
  // sync with the GOP device path and the BKY display-only miniport INF.
  Device (DISP)
  {
   Name (_HID, "BKY0001")
   Name (_UID, Zero)
   Name (_CLS, Package (3) { 0x03, Zero, Zero })
   Name (_STA, 0x0F)
   Name (_CRS, ResourceTemplate ()
   {
    Memory32Fixed (ReadWrite, 0x34380000, 0x013A7400)
   })
  }
  // Board-specific, polling THP transport. No generic HIDSPI binding or
  // GPIO interrupt claim: BKY's KMDF source owns the seven MMIO windows.
  Device (TOUC)
  {
   Name (_HID, "BKY0002")
   Name (_UID, Zero)
   Name (_STA, 0x0F)
   Name (_CRS, ResourceTemplate ()
   {
    Memory32Fixed (ReadWrite, 0xFB21F000, 0x1000)
    Memory32Fixed (ReadWrite, 0xFB21B000, 0x1000)
    Memory32Fixed (ReadWrite, 0xFB22A000, 0x1000)
    Memory32Fixed (ReadWrite, 0xFB22E000, 0x1000)
    Memory32Fixed (ReadWrite, 0xEFB06000, 0x1000)
    Memory32Fixed (ReadWrite, 0xFB228000, 0x1000)
    Memory32Fixed (ReadWrite, 0xFF7CB000, 0x1000)
   })
  }
  // Diagnostic HUFS miniport. Only the real DT host bank is assigned; do
  // not duplicate TOUC's SYSCTRL resource. The read-only guard below leaves
  // clocks/resets untouched and suppresses enumeration if inheritance is lost.
  Device (UFS0)
  {
   Name (_HID, "BKY0003")
   Name (_UID, Zero)
   // All prototype DMA buffers are explicitly noncached. No coherent-DMA
   // capability is asserted for this inherited platform configuration.
   Name (_CCA, Zero)
   OperationRegion (UCLK, SystemMemory, 0xFB21B1B8, 4)
   Field (UCLK, DWordAcc, NoLock, Preserve) { , 14, UCKE, 1 }
   OperationRegion (URST, SystemMemory, 0xFB21B214, 4)
   Field (URST, DWordAcc, NoLock, Preserve) { , 14, URSB, 1, , 4, URCR, 1 }
   Method (_STA, 0, Serialized)
   {
    If (LAnd (UCKE, LAnd (LEqual (URSB, Zero), LEqual (URCR, Zero))))
    {
     Return (0x0F)
    }
    Return (Zero)
   }
   Name (_CRS, ResourceTemplate ()
   {
    Memory32Fixed (ReadWrite, 0xFA500000, 0x00080000)
    // Real running DT: SPI 0x86, level-high => GIC INTID 134+32 = 166.
    // The diagnostic miniport leaves controller IE=0 and continues polling.
    Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 166 }
   })
  }
 }
}
