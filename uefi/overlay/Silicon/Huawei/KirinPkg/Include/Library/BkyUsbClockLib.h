// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_USB_CLOCK_LIB_H_
#define BKY_USB_CLOCK_LIB_H_
#include <Library/BkySpmiLib.h>
typedef enum {
  BkyClockMiscApb, BkyClockMiscAxi, BkyClockPhyRef, BkyClockPhyApb,
  BkyClockComboApb, BkyClockComboAux, BkyClockComboMcu,
  BkyClockControllerRef, BkyClockControllerSuspend,
  BkyClockControllerAxi, BkyClockControllerAsync, BkyClockControllerDecode,
  BkyClockBus, BkyClockCount
} BKY_USB_CLOCK;
// Caller owns all clock domains and MMIO mappings; single serialized boot CPU.
// Enables only, no reference counting/rollback. Parent PLLs must already run.
// Does not retune the shared bus divider. Never call while Linux owns hardware.
EFI_STATUS BkyUsbClockEnable (BKY_SPMI *Spmi, BKY_USB_CLOCK Clock);
// Only while the USB/DP users are quiesced/reset. High selects parent/1,
// low selects parent/2, approximately 208.906 / 104.453 MHz from the source tree.
EFI_STATUS BkyUsbClockSetBusRate (BOOLEAN High);
// Combo-PHY v2 startup workaround: AUX leaf must initially be off, with no
// other owner. Leaves the shared PMU reference on. Failure requires recovery.
EFI_STATUS BkyUsbClockPulseComboAux (BKY_SPMI *Spmi);
#endif
