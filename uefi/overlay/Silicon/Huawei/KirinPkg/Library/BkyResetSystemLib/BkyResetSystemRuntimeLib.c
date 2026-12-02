// SPDX-License-Identifier: BSD-2-Clause-Patent
// Runtime modules need virtual-map-aware board powerhold. Boot-only modules
// retain the pointer-free PSCI instance, without callbacks into freed DXE code.
#define BKY_RESET_RUNTIME 1
#include "BkyResetSystemLib.c"
