// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <Library/BkyFfaLib.h>
#include <Library/BkyComboPhyLib.h>
#include <Library/BkySpmiLib.h>
#include <Library/BkyUsb2PhyLib.h>
#include <Library/BkyUsbClockLib.h>
#include <BkyUsbDtRegisters.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>
#include <Library/PlatformUsbfnLib.h>
#include <Library/UefiBootServicesTableLib.h>

// Board facts (captured TWRP device tree + vendor interface evidence):
//  - DWC3 register region: 0xEFC00000 / 0x100000, UTMI PHY interface.
//  - FF-A PLATDRV partition 0x8004 carrying the USB TZPC service.
//  - PMIC reachable over the fixed SPMI controller/channel (SID 9).
// The stock kernel leaves GFLADJ at its reset value (no snps,fladj in the
// DT), so FrameLengthAdjust stays zeroed for both targets and platforms.

#define BKY_FFA_PLATDRV_PARTITION  0x8004
#define BKY_SPMI_PMIC_SLAVE_ID     0x9

STATIC BKY_SPMI        mSpmi;
STATIC BKY_FFA_CONTEXT mFfa;
STATIC BOOLEAN         mPhyReady;

STATIC
VOID
BkyStall (
  UINTN Microseconds
  )
{
  gBS->Stall (Microseconds);
}

STATIC
EFI_STATUS
BkyEnableUsb2Clocks (VOID)
{
  EFI_STATUS       Status;
  BKY_USB_CLOCK    Clocks[] = {
    BkyClockMiscApb,
    BkyClockMiscAxi,
    BkyClockPhyRef,
    BkyClockPhyApb,
    BkyClockControllerRef,
    BkyClockControllerSuspend,
    BkyClockControllerAxi,
    BkyClockControllerAsync,
    BkyClockControllerDecode,
    BkyClockBus
  };
  UINTN            Index;

  // USB2-only first pass: the combo-PHY wrappers (Apb/Aux/Mcu) stay off and
  // BkyUsbClockPulseComboAux is not used. Parent-before-child ordering is
  // enforced inside BkyUsbClockLib; bus rate is selected after PHY preparation.
  for (Index = 0; Index < ARRAY_SIZE (Clocks); Index++) {
    Status = BkyUsbClockEnable (&mSpmi, Clocks[Index]);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "BKY USB: clock %u failed: %r\n", (UINT32)Clocks[Index], Status));
      return Status;
    }
  }

  return EFI_SUCCESS;
}

EFI_STATUS
UsbfnPlatformGetData (
  OUT USBFN_PLATFORM_DATA *PlatformData
  )
{
  if (PlatformData == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  PlatformData->ControllerBase = 0xEFC00000;
  PlatformData->DmaMaxAddress = 0xD41FFFFF;

  // Keep USB 2.0 High Speed during the guarded combo-PHY diagnostic.
  // Initializing the shared PHY is independent of enabling USB3 negotiation.
  PlatformData->MaximumSpeed          = UsbBusSpeedHigh;
  PlatformData->SuperSpeedPhyDisabled = TRUE;
  // Captured BKY DT: snps,dis_u3_susphy_quirk. Vendor core.c clears PIPE
  // SUSPHY for this integration regardless of the negotiated USB speed.
  PlatformData->DisableUsb3Suspend     = TRUE;

  // The DWC3 node carries no snps,phyif_utmi_16_bits property and the stock
  // kernel therefore keeps GUSB2PHYCFG.PHYIF at its 8-bit reset default.
  PlatformData->UtmiWidth             = UsbfnUtmiWidth8Bit;

  // No snps,u2-free-clk-exists override in the DT: leave the reset default.
  PlatformData->Usb2FreeClockExists   = TRUE;

  // The stock kernel never programs GFLADJ on this controller.
  PlatformData->FrameLengthAdjustMask = 0;
  PlatformData->FrameLengthAdjustValue = 0;

  PlatformData->NumEndpoints          = 0; // read from GHWPARAMS3

  // Required by BkyCdcDxe: EP0 status stages are approved explicitly.
  PlatformData->DeferEp0Status        = TRUE;

  PlatformData->VendorId              = 0x12D1;
  PlatformData->ProductId             = 0x0001;

  return EFI_SUCCESS;
}

EFI_STATUS
UsbfnPlatformPhyInit (
  VOID
  )
{
  EFI_STATUS Status;
  UINT32     ResetState;
  UINT32     ClockState;
  UINT32     BusDividerBefore;
  UINT32     BusDividerAfter;
  UINT32     Reply[5] = {0};

  if (mPhyReady) {
    return EFI_SUCCESS;
  }

  // 1. Secure USB TZPC configuration over the observed FF-A transport.
  //    Transport success does not prove the service succeeded; the reply is
  //    only echoed into the log for evidence.
  DEBUG ((DEBUG_WARN, "BKY USB stage: 01-ffa-init begin\n"));
  DEBUG ((DEBUG_WARN, "BKY CALL begin: tick=%Lu name=BkyFfaInitialize\n", GetPerformanceCounter ()));
  Status = BkyFfaInitialize (&mFfa, BKY_FFA_PLATDRV_PARTITION);
  DEBUG ((DEBUG_WARN, "BKY CALL end: tick=%Lu name=BkyFfaInitialize status=%r\n", GetPerformanceCounter (), Status));
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "BKY USB: FF-A init failed: %r\n", Status));
    return Status;
  }

  DEBUG ((DEBUG_WARN, "BKY USB stage: 02-tzpc begin\n"));
  DEBUG ((DEBUG_WARN, "BKY CALL begin: tick=%Lu name=BkyFfaUsbTzpc\n", GetPerformanceCounter ()));
  Status = BkyFfaUsbTzpc (&mFfa, Reply);
  DEBUG ((DEBUG_WARN, "BKY CALL end: tick=%Lu name=BkyFfaUsbTzpc status=%r\n", GetPerformanceCounter (), Status));
  DEBUG ((
    DEBUG_WARN,
    "BKY USB: TZPC status %r reply %08x %08x %08x %08x %08x\n",
    Status, Reply[0], Reply[1], Reply[2], Reply[3], Reply[4]
    ));
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // 2. SPMI transport for the PMIC reference clock enable (PMU 0x48 bit 0).
  DEBUG ((DEBUG_WARN, "BKY USB stage: 03-spmi begin\n"));
  DEBUG ((DEBUG_WARN, "BKY CALL begin: tick=%Lu name=BkySpmiInitialize\n", GetPerformanceCounter ()));
  Status = BkySpmiInitialize (&mSpmi, BkyStall);
  DEBUG ((DEBUG_WARN, "BKY CALL end: tick=%Lu name=BkySpmiInitialize status=%r\n", GetPerformanceCounter (), Status));
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "BKY USB: SPMI init failed: %r\n", Status));
    return Status;
  }

  // 3. USB clock tree, parents before leaves.
  DEBUG ((DEBUG_WARN, "BKY USB stage: 04-clock-tree begin\n"));
  DEBUG ((DEBUG_WARN, "BKY CALL begin: tick=%Lu name=BkyEnableUsb2Clocks\n", GetPerformanceCounter ()));
  Status = BkyEnableUsb2Clocks ();
  DEBUG ((DEBUG_WARN, "BKY CALL end: tick=%Lu name=BkyEnableUsb2Clocks status=%r\n", GetPerformanceCounter (), Status));
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // 4. Partial misc/USB2 PHY preparation: misc probe prerequisite, APB/AXI,
  //    NoC idle exit, conditional SRAM, PHY clocks/unreset, VBUS valid and
  //    device eye parameters, before the guarded combo PHY sequence.
  DEBUG ((DEBUG_WARN, "BKY USB stage: 05-usb2-phy begin\n"));
  DEBUG ((DEBUG_WARN, "BKY CALL begin: tick=%Lu name=BkyUsb2PhyPrepare\n", GetPerformanceCounter ()));
  Status = BkyUsb2PhyPrepare (&mSpmi);
  DEBUG ((DEBUG_WARN, "BKY CALL end: tick=%Lu name=BkyUsb2PhyPrepare status=%r\n", GetPerformanceCounter (), Status));
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "BKY USB: USB2 PHY prepare failed: %r\n", Status));
    return Status;
  }

  // Diagnostic profile: cable orientation was captured as sysfs value 1.
  // hw_pd.c maps false/normal to "1"; this is a fixed test profile, not a
  // Type-C detector. Keep USB speed at HS. Only start from a quiescent state:
  // all combo reset lines asserted and AUX leaf off. Do not read DWC3
  // registers before controller unreset: v16 triggered SError doing that.
  ResetState = MmioRead32 (0xEFB02028);
  ClockState = MmioRead32 (0xEFB02008);
  DEBUG ((DEBUG_WARN, "BKY USB combo guard: reset=%08x clock=%08x orientation=normal-fixed-test\n",
    ResetState, ClockState));
  if (((ResetState & 0x500020) != 0x500020) ||
      ((ClockState & 0x800000) != 0)) {
    DEBUG ((DEBUG_ERROR, "BKY USB: combo init refused; inherited hardware is not quiescent\n"));
    return EFI_NOT_READY;
  }
  DEBUG ((DEBUG_WARN, "BKY USB stage: 05b-combo-phy begin\n"));
  DEBUG ((DEBUG_WARN, "BKY CALL begin: tick=%Lu name=BkyComboPhyConfigureUsbOnly\n", GetPerformanceCounter ()));
  Status = BkyComboPhyConfigureUsbOnly (&mSpmi, BkyCableNormal);
  DEBUG ((DEBUG_WARN, "BKY CALL end: tick=%Lu name=BkyComboPhyConfigureUsbOnly status=%r\n", GetPerformanceCounter (), Status));
  DEBUG ((DEBUG_WARN, "BKY USB: combo init result=%r reset=%08x clock=%08x\n",
    Status, MmioRead32 (0xEFB02028), MmioRead32 (0xEFB02008)));
  if (EFI_ERROR (Status)) {
    return Status;
  }
  if ((MmioRead32 (0xEFB02028) & 0x500020) != 0) {
    DEBUG ((DEBUG_ERROR, "BKY USB: combo reset release readback mismatch\n"));
    return EFI_DEVICE_ERROR;
  }

  // Vendor new-frame path selects HIGH_FREQUENCY after PHY preparation and
  // before controller unreset. char-cs div_hsdt1_usbdp uses CLKDIV30[9:8];
  // divide-by-one selects the source nominally ~209MHz, matching captured DT.
  // Record inherited state to distinguish a real rate correction from no-op.
  DEBUG ((DEBUG_WARN, "BKY USB stage: 06-bus-rate begin\n"));
  BusDividerBefore = MmioRead32 (0xFFB85710);
  DEBUG ((DEBUG_WARN, "BKY CALL begin: tick=%Lu name=BkyUsbClockSetBusRate\n", GetPerformanceCounter ()));
  Status = BkyUsbClockSetBusRate (TRUE);
  DEBUG ((DEBUG_WARN, "BKY CALL end: tick=%Lu name=BkyUsbClockSetBusRate status=%r\n", GetPerformanceCounter (), Status));
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "BKY USB: bus high-rate selection failed: %r\n", Status));
    return Status;
  }
  BusDividerAfter = MmioRead32 (0xFFB85710);
  DEBUG ((DEBUG_WARN, "BKY USB bus: divider=%08x->%08x parent=%08x gate=%08x\n",
    BusDividerBefore, BusDividerAfter,
    MmioRead32 (0xFFB8570C), MmioRead32 (0xFFB85048)));
  if ((BusDividerAfter & 0x300) != 0) {
    DEBUG ((DEBUG_ERROR, "BKY USB: bus divider readback mismatch\n"));
    return EFI_DEVICE_ERROR;
  }

  // Captured controller node's unreset tuple, after its clocks are enabled.
  // Releasing reset lines does not prove PHY lock or DMA readiness.
  (VOID)mBkyUsbSequences;
  DEBUG ((DEBUG_WARN, "BKY USB stage: 07-controller-unreset begin\n"));
  DEBUG ((DEBUG_WARN, "BKY CALL begin: tick=%Lu name=BkyUsbRegWrite\n", GetPerformanceCounter ()));
  Status = BkyUsbRegWrite (mBkyControllerUnreset, ARRAY_SIZE (mBkyControllerUnreset));
  DEBUG ((DEBUG_WARN, "BKY CALL end: tick=%Lu name=BkyUsbRegWrite status=%r\n", GetPerformanceCounter (), Status));
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "BKY USB: controller unreset failed: %r\n", Status));
    return Status;
  }

  // Vendor chip_usb_controller_init explicitly requires 10ms after unreset.
  BkyStall (10000);
  // Fixed, read-only snapshots of banks already used by the sequence.
  DEBUG ((DEBUG_WARN, "BKY USB state: clock=%08x reset=%08x ref=%08x\n",
    MmioRead32 (0xEFB02008), MmioRead32 (0xEFB02028),
    MmioRead32 (0xEFB020A8)));
  DEBUG ((DEBUG_WARN, "BKY USB SRAM: efuse=%08x sp=%08x/%08x/%08x tp=%08x\n",
    MmioRead32 (0xFB21B00C), MmioRead32 (0xEFA023C4),
    MmioRead32 (0xEFA023C8), MmioRead32 (0xEFA023CC),
    MmioRead32 (0xFB913104)));
  mPhyReady = TRUE;
  DEBUG ((DEBUG_WARN, "BKY USB: USB2 prepare and controller unreset finished\n"));

  return EFI_SUCCESS;
}

EFI_STATUS
UsbfnPlatformPhyExit (
  VOID
  )
{
  // The implemented libraries bring the PHY up once after reset and expose
  // no rollback. Report success without pretending to shut the PHY down;
  // the driver only calls this on StopController paths.
  mPhyReady = FALSE;
  return EFI_SUCCESS;
}

BOOLEAN
UsbfnPlatformIsVbusPresent (
  VOID
  )
{
  // No proven VBUS sample point on this board yet. Returning TRUE makes the
  // shared driver fall back to the controller link state.
  return TRUE;
}
