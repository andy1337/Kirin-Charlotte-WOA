// SPDX-License-Identifier: BSD-2-Clause-Patent
// BKY diagnostic boot owner, single CPU. Fixed captured watchdog0 aperture.
// Only service an already enabled watchdog with nonzero inherited thresholds.
// Preserve timeout, interrupt/reset masks and enable state. No automatic retry.
// Storage enumeration may call the service hundreds of times before CDC
// connects. Bound routine trace output, never the actual watchdog servicing.
STATIC BOOLEAN
BkyWatchdogTraceDue (UINT64 NowNs)
{
  STATIC UINTN InitialCount;
  STATIC UINT64 LastNs;
  if (InitialCount < 8 || NowNs - LastNs >= 1000000000ULL) {
    if (InitialCount < 8) { InitialCount++; }
    LastNs = NowNs;
    return TRUE;
  }
  return FALSE;
}
STATIC EFI_STATUS
BkyServiceInheritedApWatchdog (VOID)
{
  CONST UINTN Base = 0xFF4E1000;
  UINT32 Before, After;
  if ((MmioRead32 (Base + 0x014) & 1) == 0) {
    return EFI_NOT_STARTED;
  }
  if ((MmioRead32 (Base + 0x00C) == 0) || (MmioRead32 (Base + 0x010) == 0)) {
    return EFI_DEVICE_ERROR;
  }
  Before = MmioRead32 (Base + 0x030);
  // charlotte wdt_v500.c wdt_ping register sequence.
  MmioWrite32 (Base + 0x000, 0x1AAEE533);
  MmioWrite32 (Base + 0x018, 1);
  MmioWrite32 (Base + 0x004, 1);
  (VOID)MmioRead32 (Base + 0x000);
  (VOID)MmioRead32 (Base + 0x004);
  After = MmioRead32 (Base + 0x030);
  if (BkyWatchdogTraceDue (GetTimeInNanoSecond (GetPerformanceCounter ()))) {
  DEBUG ((DEBUG_WARN, "BKY APWDT serviced: tick=%Lu before=%08x after=%08x\n",
    GetPerformanceCounter (), Before, After));
  }
  return EFI_SUCCESS;
}
