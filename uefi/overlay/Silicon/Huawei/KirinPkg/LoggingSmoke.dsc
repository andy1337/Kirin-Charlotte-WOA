# Compile-only target. This does not produce a bootable BKY firmware image.
[Defines]
  PLATFORM_NAME = BkyLoggingSmoke
  PLATFORM_GUID = f64e814e-a689-481c-b47b-c3c021e14897
  PLATFORM_VERSION = 0.1
  DSC_SPECIFICATION = 0x00010005
!ifdef BKY_COMPILE_TRANSPORT
  OUTPUT_DIRECTORY = Build/BkyLoggingCompileOnly
!else
  OUTPUT_DIRECTORY = Build/BkyLoggingSmoke
!endif
  SUPPORTED_ARCHITECTURES = AARCH64
  BUILD_TARGETS = DEBUG|RELEASE
  SKUID_IDENTIFIER = DEFAULT

!ifdef BKY_COMPILE_TRANSPORT
# Synthetic compile fixture ONLY. Not a BKY memory-map choice. Never execute
# this artifact on hardware: it exists to prevent constant-zero PCDs causing
# the linker to discard the entire USB transport and hide link failures.
[PcdsFixedAtBuild]
  gKirinPkgTokenSpaceGuid.PcdBkyLogBase|0x100000
  gKirinPkgTokenSpaceGuid.PcdBkyLogSize|0x10000
!endif

[LibraryClasses]
  BkyBootLogLib|KirinPkg/Library/BkyBootLogLib/BkyBootLogLib.inf
  BkyComboPhyLib|KirinPkg/Library/BkyComboPhyLib/BkyComboPhyLib.inf
  BkyUsb2PhyLib|KirinPkg/Library/BkyUsb2PhyLib/BkyUsb2PhyLib.inf
  BkyUsbClockLib|KirinPkg/Library/BkyUsbClockLib/BkyUsbClockLib.inf
  BkySpmiLib|KirinPkg/Library/BkySpmiLib/BkySpmiLib.inf
  NULL|MdePkg/Library/CompilerIntrinsicsLib/CompilerIntrinsicsLib.inf
  BkyUsbRegLib|KirinPkg/Library/BkyUsbRegLib/BkyUsbRegLib.inf
  IoLib|MdePkg/Library/BaseIoLibIntrinsic/BaseIoLibIntrinsic.inf
  SerialPortLib|KirinPkg/Library/BkySerialPortLib/BkySerialPortLib.inf
  ArmSmcLib|MdePkg/Library/ArmSmcLib/ArmSmcLib.inf
  BkyFfaLib|KirinPkg/Library/BkyFfaLib/BkyFfaLib.inf
  BkyUsbControlLib|KirinPkg/Library/BkyUsbControlLib/BkyUsbControlLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
  DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
  PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  UefiBootServicesTableLib|MdePkg/Library/UefiBootServicesTableLib/UefiBootServicesTableLib.inf
  UefiDriverEntryPoint|MdePkg/Library/UefiDriverEntryPoint/UefiDriverEntryPoint.inf
  StackCheckLib|MdePkg/Library/StackCheckLibNull/StackCheckLibNull.inf
  BkyCdcLib|KirinPkg/Library/BkyCdcLib/BkyCdcLib.inf
  BkyLogRingLib|KirinPkg/Library/BkyLogRingLib/BkyLogRingLib.inf

[Components]
  KirinPkg/Library/BkyComboPhyLib/BkyComboPhyLib.inf
  KirinPkg/Library/BkyUsb2PhyLib/BkyUsb2PhyLib.inf
  KirinPkg/Library/BkyUsbClockLib/BkyUsbClockLib.inf
  KirinPkg/Library/BkySpmiLib/BkySpmiLib.inf
  KirinPkg/Library/BkyUsbRegLib/BkyUsbRegLib.inf
  KirinPkg/Library/BkySerialPortLib/BkySerialPortLib.inf
  KirinPkg/Library/BkyFfaLib/BkyFfaLib.inf
  KirinPkg/Library/BkyLogRingLib/BkyLogRingLib.inf
  KirinPkg/Library/BkyCdcLib/BkyCdcLib.inf
  KirinPkg/Library/BkyUsbControlLib/BkyUsbControlLib.inf
  KirinPkg/Drivers/BkyCdcDxe/BkyCdcDxe.inf
