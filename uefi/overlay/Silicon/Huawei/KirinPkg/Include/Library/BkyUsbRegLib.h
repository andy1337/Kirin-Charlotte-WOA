// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_USB_REG_LIB_H_
#define BKY_USB_REG_LIB_H_
#include <Uefi.h>
typedef enum { BkyRegWrite, BkyRegHiword, BkyRegMasked, BkyRegCompare } BKY_REG_KIND;
typedef struct {
  UINTN Address;
  BKY_REG_KIND Kind;
  UINT32 Value;
  UINT32 Mask;
} BKY_USB_REG;
typedef VOID (*BKY_USB_DELAY)(UINTN Microseconds);

// Only captured BKY USB syscon ranges, resolved parent CRG, and the specifically
// listed combo-PHY v2 configuration offsets are allowed.
// Caller must establish mappings, security permissions and clocks beforehand.
// Entire array is validated before any access. No allocation or implicit reset.
EFI_STATUS BkyUsbRegWrite (CONST BKY_USB_REG *Operations, UINTN Count);
EFI_STATUS BkyUsbRegTest (CONST BKY_USB_REG *Operation, BOOLEAN *Matches);
// Attempts is 1..10000, interval is 0..1000 us. Delay required for nonzero interval.
EFI_STATUS BkyUsbRegWait (CONST BKY_USB_REG *Operation, UINTN Attempts,
                         UINTN IntervalUs, BKY_USB_DELAY Delay);
#endif
