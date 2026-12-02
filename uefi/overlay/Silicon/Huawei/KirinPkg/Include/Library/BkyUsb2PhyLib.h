// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_USB2_PHY_LIB_H_
#define BKY_USB2_PHY_LIB_H_
#include <Library/BkySpmiLib.h>
// Partial bring-up stage, NOT full PlatformUsbfnLib/USB readiness.
// Caller must finish/validate secure TZPC setup, own USB/DP hardware, map all
// MMIO and establish parent PLLs. One serialized boot CPU, invoke once only.
// Performs misc/NoC/SRAM and USB2 device PHY register programming only.
// No combo-PHY, controller unreset, DMA setup or analog lock claim is included.
// Failure leaves partial initialization; caller must recover before retry.
EFI_STATUS BkyUsb2PhyPrepare (BKY_SPMI *Spmi);
#endif
