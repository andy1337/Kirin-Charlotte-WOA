  INF MdeModulePkg/Core/Dxe/DxeMain.inf
  INF MdeModulePkg/Universal/PCD/Dxe/Pcd.inf
  INF ArmPkg/Drivers/CpuDxe/CpuDxe.inf
  INF MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf
  INF MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf
  INF MdeModulePkg/Universal/WatchdogTimerDxe/WatchdogTimer.inf
  INF MdeModulePkg/Universal/CapsuleRuntimeDxe/CapsuleRuntimeDxe.inf
  INF MdeModulePkg/Universal/ReportStatusCodeRouter/RuntimeDxe/ReportStatusCodeRouterRuntimeDxe.inf
  INF MdeModulePkg/Universal/StatusCodeHandler/RuntimeDxe/StatusCodeHandlerRuntimeDxe.inf
  INF MdeModulePkg/Universal/Variable/RuntimeDxe/VariableRuntimeDxe.inf
  INF EmbeddedPkg/EmbeddedMonotonicCounter/EmbeddedMonotonicCounter.inf
  INF EmbeddedPkg/SimpleTextInOutSerial/SimpleTextInOutSerial.inf
  INF MdeModulePkg/Universal/ResetSystemRuntimeDxe/ResetSystemRuntimeDxe.inf
  INF EmbeddedPkg/RealTimeClockRuntimeDxe/RealTimeClockRuntimeDxe.inf
  INF EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf
  INF MdeModulePkg/Universal/DevicePathDxe/DevicePathDxe.inf
  INF MdeModulePkg/Universal/PrintDxe/PrintDxe.inf
  INF ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf
  INF ArmPkg/Drivers/TimerDxe/TimerDxe.inf

  # USB debug transport: shared DWC3 function controller + CDC ACM log drain.
  INF SamsungPkg/Drivers/UsbfnDwc3Dxe/UsbfnDwc3Dxe.inf
  INF KirinPkg/Drivers/BkyCdcDxe/BkyCdcDxe.inf

  # Milestone BDS stub: keeps the DXE dispatch/event loop alive after all
  # drivers have run so the CDC transport can stream logs. Replaced by a
  # real BDS once storage/display bring-up starts.
  INF KirinPkg/Drivers/BkyBdsStubDxe/BkyBdsStubDxe.inf

  # Shell runtime protocols and FV application; no storage drivers.
  INF MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf
  INF MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf
  INF ShellPkg/Application/Shell/Shell.inf

  INF KirinPkg/Drivers/BkyGopDxe/BkyGopDxe.inf

  # Standard EDK2/Mu console and unmodified native boot menu application.
  INF KirinPkg/Drivers/BkyGraphicsConsoleDxe/GraphicsConsoleDxe.inf
  INF MdeModulePkg/Application/BootManagerMenuApp/BootManagerMenuApp.inf
  INF MdeModulePkg/Universal/SetupBrowserDxe/SetupBrowserDxe.inf

  FILE FREEFORM = PCD (gOemPkgTokenSpaceGuid.PcdLogoFile) {
    SECTION RAW = SiliciumPkg/Include/Resources/BootLogo.bmp
    SECTION UI = "BootLogo.bmp"
  }

  INF MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf
  INF MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf

  INF MdeModulePkg/Universal/Acpi/AcpiTableDxe/AcpiTableDxe.inf
  INF MdeModulePkg/Universal/SmbiosDxe/SmbiosDxe.inf

  INF FatPkg/EnhancedFatDxe/Fat.inf

  # Original Hi1105 volatile Bluetooth firmware and native calibration data.
  FILE FREEFORM = B7828401-6F54-4B84-A1B2-040000000001 {
    SECTION RAW = KirinPkg/Include/Resources/BkyRadio/VECTORS.bin
  }
  FILE FREEFORM = B7828402-6F54-4B84-A1B2-040000000002 {
    SECTION RAW = KirinPkg/Include/Resources/BkyRadio/RAM_VECTOR.bin
  }
  FILE FREEFORM = B7828403-6F54-4B84-A1B2-040000000003 {
    SECTION RAW = KirinPkg/Include/Resources/BkyRadio/Calibration.bin
  }
  FILE FREEFORM = B7828404-6F54-4B84-A1B2-040000000004 {
    SECTION RAW = KirinPkg/Include/Resources/BkyRadio/WL_ITCM.bin
  }
  FILE FREEFORM = B7828405-6F54-4B84-A1B2-040000000005 {
    SECTION RAW = KirinPkg/Include/Resources/BkyRadio/PLAT_RAM_EXCEPTION.bin
  }
