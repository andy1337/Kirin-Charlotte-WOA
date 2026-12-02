##
#  Huawei MatePad Air 2024 (BKY-W20N / charlotte / Kirin T90) platform build.
#
#  Evidence-backed constants live in KirinPkg.dsc.inc. FD_BASE/FD_SIZE/
#  FD_BLOCKS are injected by the build script and consumed by bky.fdf.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  PLATFORM_NAME                  = bky
  PLATFORM_GUID                  = 5A42B766-8571-4AE9-A0C5-5D61BDADE309
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/bkyPkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = bkyPkg/bky.fdf
  # Inherited scanout validated on real hardware by v28/v29.
  USE_CUSTOM_DISPLAY_DRIVER      = 1

!include KirinPkg/KirinPkg.dsc.inc

[LibraryClasses]
  BkyUfsReadLib|KirinPkg/Library/BkyUfsReadLib/BkyUfsReadLib.inf
  #
  # Evidence-backed firmware memory map for this board.
  #
  MemoryMapLib|bkyPkg/Library/MemoryMapLib/MemoryMapLib.inf

[BuildOptions]
  # The local GCC toolchain defaults emit stack canaries referencing
  # __stack_chk_guard, which has no runtime in the firmware. The firmware
  # image is built freestanding; disable the protector platform-wide.
  *_GCC_AARCH64_CC_FLAGS = -fno-stack-protector

[Components]
  # Nothing device-specific yet; all shared components come from the
  # included silicon layers.

!include bkyPkg/Include/Shell.inc
