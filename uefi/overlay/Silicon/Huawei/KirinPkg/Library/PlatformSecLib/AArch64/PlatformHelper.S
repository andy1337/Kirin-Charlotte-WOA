//
// SPDX-License-Identifier: BSD-2-Clause-Patent
//

.text
.balign 4
.global ASM_PFX(PlatformAssemblyInitialize)
.type ASM_PFX(PlatformAssemblyInitialize), %function
ASM_PFX(PlatformAssemblyInitialize):
  // No assembly-level platform setup is needed before the generic SEC
  // exception/stack configuration on this SoC.
  ret
.size ASM_PFX(PlatformAssemblyInitialize), .-ASM_PFX(PlatformAssemblyInitialize)
