// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_COMBO_PHY_LIB_H_
#define BKY_COMBO_PHY_LIB_H_
#include <Library/BkySpmiLib.h>
typedef enum { BkyCableNormal, BkyCableFlipped, BkyCableUnknown } BKY_CABLE_ORIENTATION;
// Caller must establish orientation, quiesce DP/USB, validate secure setup and
// mappings, and finish USB2/misc preparation. AUX leaf must initially be off.
// Single boot CPU, one invocation after reset; any failure requires external
// recovery. No Type-C policy, role switching, MCU firmware or rollback here.
EFI_STATUS BkyComboPhyConfigureUsbOnly (BKY_SPMI *Spmi, BKY_CABLE_ORIENTATION Orientation);
#endif
