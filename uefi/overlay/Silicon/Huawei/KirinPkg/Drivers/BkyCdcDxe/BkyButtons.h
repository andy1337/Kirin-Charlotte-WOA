// SPDX-License-Identifier: BSD-2-Clause-Patent
// Source: captured DT PMIC SID9, CONFIG_PMIC_21V900_PMU, keypad_pmic.c,
// charlotte PMIC_STATUS{0,2}_ADDR and powerkey_spmi.c POWERKEY_PRESS.
// Reads only; do not clear interrupt latches, alter GPIO mux or long-press reset.
#include <Library/BkySpmiLib.h>
STATIC BKY_SPMI mButtonSpmi;
STATIC BOOLEAN mButtonInit, mButtonSampled, mButtonDisabled;
STATIC UINT64 mButtonLastPoll, mButtonChanged;
STATIC UINT8 mButtonCandidate, mButtonStable, mButtonArmed, mButtonErrors;
STATIC VOID
BkyButtonDelay (UINTN Us) { MicroSecondDelay (Us); }
STATIC UINT8
BkyPollButtons (VOID)
{
  UINT64 Now = GetTimeInNanoSecond (GetPerformanceCounter ());
  UINT8 S0 = 0, S2 = 0, Pressed, NewPress, Result = 0;
  EFI_STATUS Status;
  EFI_TPL Old;
  if (mButtonDisabled || (mButtonSampled && Now - mButtonLastPoll < 20000000ULL)) { return 0; }
  // The shared SPMI command channel must not be interleaved by event callbacks.
  Old = gBS->RaiseTPL (TPL_NOTIFY);
  mButtonLastPoll = Now;
  if (!mButtonInit) {
    Status = BkySpmiInitialize (&mButtonSpmi, BkyButtonDelay);
    if (EFI_ERROR (Status)) { mButtonDisabled = TRUE; gBS->RestoreTPL (Old); return 0; }
    mButtonSpmi.Quiet = TRUE;
    mButtonInit = TRUE;
  }
  Status = BkySpmiRead8 (&mButtonSpmi, 9, 0x0006, &S0);
  if (!EFI_ERROR (Status)) { Status = BkySpmiRead8 (&mButtonSpmi, 9, 0x0008, &S2); }
  if (EFI_ERROR (Status)) {
    if (++mButtonErrors >= 3 || mButtonSpmi.Faulted) {
      mButtonDisabled = TRUE;
      DEBUG ((DEBUG_ERROR, "BKY BUTTONS disabled: status=%r; CDC input retained\n", Status));
    }
    gBS->RestoreTPL (Old);
    return 0;
  }
  mButtonErrors = 0;
  Pressed = ((S2 & 2) == 0 ? 1 : 0) | ((S2 & 4) == 0 ? 2 : 0) | ((S0 & 0x80) != 0 ? 4 : 0);
  if (!mButtonSampled) {
    mButtonSampled = TRUE;
    mButtonCandidate = mButtonStable = Pressed;
    mButtonArmed = (UINT8)(~Pressed & 7);
    mButtonChanged = Now;
    DEBUG ((DEBUG_WARN, "BKY BUTTONS first: sid=9 status0=%02x status2=%02x pressed=%x; release boot-held keys to arm\n", S0, S2, Pressed));
  } else if (Pressed != mButtonCandidate) {
    mButtonCandidate = Pressed;
    mButtonChanged = Now;
  } else if (Pressed != mButtonStable && Now - mButtonChanged >= 40000000ULL) {
    NewPress = (UINT8)(Pressed & ~mButtonStable & mButtonArmed);
    mButtonArmed |= (UINT8)(~Pressed & 7);
    mButtonStable = Pressed;
    // Suppress combinations. Confirm only on one debounced press, no repeat.
    if (Pressed == 1 && NewPress == 1) { Result = 0x80; }
    if (Pressed == 2 && NewPress == 2) { Result = 0x81; }
    if (Pressed == 4 && NewPress == 4) { Result = '\r'; }
    DEBUG ((DEBUG_WARN, "BKY BUTTONS stable: status0=%02x status2=%02x pressed=%x key=%02x\n", S0, S2, Pressed, Result));
  }
  gBS->RestoreTPL (Old);
  return Result;
}
