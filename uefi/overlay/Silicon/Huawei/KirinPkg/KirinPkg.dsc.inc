##
#  Kirin T90 (BKY-W20N / charlotte) silicon layer for Project Silicium.
#
#  Evidence source: captured TWRP device tree and docs/ in the BKY-WOA
#  workspace. Addresses are board evidence, never borrowed from another SoC.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

!include SiliciumPkg/SiliciumPkg.dsc.inc

[PcdsFixedAtBuild]
  gKirinPkgTokenSpaceGuid.PcdBkyBootLogBase|0x10900000
  gKirinPkgTokenSpaceGuid.PcdBkyBootLogSize|0x40000
  #
  # DDR: first bank 0x00000000 + 0xE0000000 (3.5 GiB). Higher banks exist but
  # the firmware currently only describes the first bank in its memory map.
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x00000000

  #
  # GIC v3: distributor 0xFF000000/0x10000, redistributors 0xFF040000 with
  # 0x20000 stride. 12 CPUs need 0x180000 of redistributor space.
  #
  gArmTokenSpaceGuid.PcdGicDistributorBase|0xFF000000
  gArmTokenSpaceGuid.PcdGicRedistributorsBase|0xFF040000
  gArmTokenSpaceGuid.PcdGicInterruptInterfaceBase|0xFF040000

  #
  # PSCI is specified with the HVC conduit in the captured device tree.
  # The ArmPkg default is SMC and must not be inherited. FF-A keeps its own
  # independently observed SMC transport inside BkyFfaLib.
  #
  gArmTokenSpaceGuid.PcdMonitorConduitHvc|TRUE

  #
  # UEFI Stack (inside the 0xCA380000-0xE0000000 reserved-memory-free window).
  #
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0xD4200000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  #
  # BKY firmware RAM layout, inside the same window. The window between
  # 0xCA380000 and 0xE0000000 has no overlap with any of the 66 captured
  # reserved-memory nodes and is far from the 0x80000000 bootloader staging
  # area (original initrd location) and the low RAM decompression candidates.
  #   0xD0000000 + 0x200000  UEFI FD (FD_BASE/FD_SIZE, also used by BootShim)
  #   0xD0200000 + 0x4000000 DXE Heap
  #   0xD4200000 + 0x40000   UEFI Stack
  #   0xD4240000 + 0x1000    BootShim entry evidence (PcdBkyEntryEvidenceBase)
  #   0xD4250000 + 0x10000   Early log ring (PcdBkyLogBase/PcdBkyLogSize)
  # BootShim/BootShim.S EVIDENCE_BASE must stay equal to PcdBkyEntryEvidenceBase.
  #
  # Ramoops mirror: console zone of the captured DT pstore-mem region
  # (0x2FC40000 + 0x60000). Persisted logs survive warm reset and are
  # collected by the next Linux boot as /sys/fs/pstore/console-ramoops-0.
  #
  gKirinPkgTokenSpaceGuid.PcdBkyEntryEvidenceBase|0xD4240000
  gKirinPkgTokenSpaceGuid.PcdBkyLogBase|0xD4250000
  gKirinPkgTokenSpaceGuid.PcdBkyLogSize|0x10000
  gKirinPkgTokenSpaceGuid.PcdBkyRamoopsConsoleBase|0x2FCA0000
  gKirinPkgTokenSpaceGuid.PcdBkyRamoopsConsoleSize|0x80000

  #
  # SMBIOS strings (SEC banner + later SMBIOS table work).
  #
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Huawei"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"MatePad Air 2024"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"BKY-W20N"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"MatePad_Air_2024_BKY-W20N"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"MatePad Air 2024"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosProcessorModel|"HiSilicon Kirin T90"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosProcessorPartNumber|"KirinT90"

[LibraryClasses]
  ResetSystemLib|KirinPkg/Library/BkyResetSystemLib/BkyResetSystemLib.inf
  HwResetSystemLib|KirinPkg/Library/BkyResetSystemLib/BkyResetSystemLib.inf
  FrameBufferBltLib|MdeModulePkg/Library/FrameBufferBltLib/FrameBufferBltLib.inf
  BkyBootLogLib|KirinPkg/Library/BkyBootLogLib/BkyBootLogLib.inf
  #
  # Kirin USB bring-up library instances shared by the platform layer and
  # the CDC driver.
  #
  BkyComboPhyLib|KirinPkg/Library/BkyComboPhyLib/BkyComboPhyLib.inf
  BkyUsb2PhyLib|KirinPkg/Library/BkyUsb2PhyLib/BkyUsb2PhyLib.inf
  BkyUsbClockLib|KirinPkg/Library/BkyUsbClockLib/BkyUsbClockLib.inf
  BkySpmiLib|KirinPkg/Library/BkySpmiLib/BkySpmiLib.inf
  BkyUsbRegLib|KirinPkg/Library/BkyUsbRegLib/BkyUsbRegLib.inf
  BkyFfaLib|KirinPkg/Library/BkyFfaLib/BkyFfaLib.inf
  BkyLogRingLib|KirinPkg/Library/BkyLogRingLib/BkyLogRingLib.inf
  BkyCdcLib|KirinPkg/Library/BkyCdcLib/BkyCdcLib.inf
  BkyUsbControlLib|KirinPkg/Library/BkyUsbControlLib/BkyUsbControlLib.inf

  #
  # Debug transport: always the early RAM log ring. SEC initializes the ring
  # exactly once; CDC DXE drains it to the host. Unplugged hosts never block.
  #
  SerialPortLib|KirinPkg/Library/BkySerialPortLib/BkySerialPortLib.inf

  #
  # SEC: log ring init + bootloader handoff evidence logging.
  #
  PlatformSecLib|KirinPkg/Library/PlatformSecLib/PlatformSecLib.inf

  #
  # USB function platform layer: Kirin clocks/PHY/security sequencing feeding
  # the shared DWC3 controller driver.
  #
  PlatformUsbfnLib|KirinPkg/Library/PlatformUsbfnLib/PlatformUsbfnLib.inf

[Components]
  #
  # USB function controller (shared DWC3 driver) and the BKY CDC ACM class
  # driver on top of it. Both are dispatched into the platform FV by the
  # device FDF.
  #
  SamsungPkg/Drivers/UsbfnDwc3Dxe/UsbfnDwc3Dxe.inf
  KirinPkg/Drivers/BkyCdcDxe/BkyCdcDxe.inf
  KirinPkg/Drivers/BkyBdsStubDxe/BkyBdsStubDxe.inf
  MdeModulePkg/Universal/SmbiosDxe/SmbiosDxe.inf

[Components]
  KirinPkg/Drivers/BkyGopDxe/BkyGopDxe.inf {
    <LibraryClasses>
      DisplayDeviceStateLib|MsGraphicsPkg/Library/DisplayDeviceStateLibNull/DisplayDeviceStateLibNull.inf
  }

[PcdsDynamicDefault]
  gEfiMdeModulePkgTokenSpaceGuid.PcdConOutColumn|100
  gEfiMdeModulePkgTokenSpaceGuid.PcdConOutRow|31
  gEfiMdeModulePkgTokenSpaceGuid.PcdSetupConOutColumn|100
  gEfiMdeModulePkgTokenSpaceGuid.PcdSetupConOutRow|31
  gEfiMdeModulePkgTokenSpaceGuid.PcdSetupVideoHorizontalResolution|2800
  gEfiMdeModulePkgTokenSpaceGuid.PcdSetupVideoVerticalResolution|1840

[Components]
  KirinPkg/Drivers/BkyGraphicsConsoleDxe/GraphicsConsoleDxe.inf

# BKY's boot log writer uses physical RAM addresses and IRQ masking. It must
# never be linked into runtime modules executed under the OS virtual map.
[LibraryClasses.common.DXE_RUNTIME_DRIVER]
  ResetSystemLib|KirinPkg/Library/BkyResetSystemLib/BkyResetSystemRuntimeLib.inf
  HwResetSystemLib|KirinPkg/Library/BkyResetSystemLib/BkyResetSystemRuntimeLib.inf
  SerialPortLib|MdePkg/Library/BaseSerialPortLibNull/BaseSerialPortLibNull.inf
  DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
  ReportStatusCodeLib|MdeModulePkg/Library/RuntimeDxeReportStatusCodeLib/RuntimeDxeReportStatusCodeLib.inf
