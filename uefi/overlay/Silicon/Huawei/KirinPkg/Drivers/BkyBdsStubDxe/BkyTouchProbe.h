// SPDX-License-Identifier: BSD-2-Clause-Patent
// v56: inherited touch resources, read-only. Addresses/offsets are from the
// captured BKY DT and Huawei spi_v500/gpio_hiv500/clk-char-cs sources.
// Do not read SPI DOUT (consumes FIFO), clear interrupts, change clocks,
// reset the panel, or claim a functional Windows touch driver from this probe.
#ifndef BKY_TOUCH_PROBE_H
#define BKY_TOUCH_PROBE_H
#include "BkyTouchPio.h"

STATIC UINT32
BkyTouchRead (CONST CHAR8 *Name, UINTN Address)
{
  UINT32 Value;
  DEBUG ((DEBUG_WARN, "BKY TOUCH read begin: %a address=%lx\n", Name, (UINT64)Address));
  Value = MmioRead32 (Address);
  DEBUG ((DEBUG_WARN, "BKY TOUCH read end: %a address=%lx value=%08x\n", Name, (UINT64)Address, Value));
  return Value;
}

STATIC VOID
BkyTouchProbe (VOID)
{
  UINT32 Gate, Clock, SourceMask;
  DEBUG ((DEBUG_WARN, "BKY TOUCH v56 inherited resource snapshot begin; no hardware writes\n"));
  Gate = BkyTouchRead ("SPI3_GATE_STATUS", 0xFB21B1B8);
  Clock = BkyTouchRead ("SPI3_SOURCE_DIV_GATE", 0xFB21B2A8);
  BkyTouchRead ("SPI3_ULP_DIV", 0xFB21B2AC);
  BkyTouchRead ("LOCK27_GROUP3_STATUS", 0xFF7CB02C);
  BkyTouchRead ("MUX173", 0xFB228724);
  BkyTouchRead ("MUX174", 0xFB228728);
  BkyTouchRead ("MUX175", 0xFB22872C);
  BkyTouchRead ("MUX177_CS", 0xFB228730);
  BkyTouchRead ("GPIO5_CS17_CTRL", 0xFB22A04C);
  BkyTouchRead ("GPIO5_SOURCE", 0xFB22A0DC);
  BkyTouchRead ("GPIO6_IRQ30_CTRL", 0xFB22E080);
  BkyTouchRead ("GPIO6_SOURCE", 0xFB22E0DC);
  BkyTouchRead ("GPIO11_RESET0_CTRL", 0xEFB06008);
  BkyTouchRead ("GPIO11_SOURCE", 0xEFB060DC);
  // bit15 selects ULPPLL (gate13); otherwise SPLL (gate14). Never access
  // the controller through a disabled parent/APB gate.
  SourceMask = ((Clock & BIT15) != 0) ? BIT13 : BIT14;
  if (((Gate & BIT10) == 0) || ((Clock & SourceMask) == 0)) {
    DEBUG ((DEBUG_WARN, "BKY TOUCH SPI3 snapshot skipped: gated gate=%08x clock=%08x\n", Gate, Clock));
  } else {
    BkyTouchRead ("SPI3_CSCR", 0xFB21F000);
    BkyTouchRead ("SPI3_COMMONCR", 0xFB21F004);
    BkyTouchRead ("SPI3_ENR", 0xFB21F008);
    BkyTouchRead ("SPI3_FIFOCR", 0xFB21F00C);
    BkyTouchRead ("SPI3_IMC", 0xFB21F010);
    BkyTouchRead ("SPI3_SR", 0xFB21F01C);
    BkyTouchRead ("SPI3_RIS", 0xFB21F020);
    BkyTouchRead ("SPI3_MIS", 0xFB21F024);
    BkyTouchRead ("SPI3_VERSION", 0xFB21FFE0);
  }
  DEBUG ((DEBUG_WARN, "BKY TOUCH v56 inherited resource snapshot complete\n"));
}

STATIC unsigned int
BkyTouchSpiRead (VOID *Context, unsigned int Offset)
{
  (VOID)Context;
  return MmioRead32 (0xFB21F000 + Offset);
}

STATIC VOID
BkyTouchSpiWrite (VOID *Context, unsigned int Offset, unsigned int Value)
{
  (VOID)Context;
  MmioWrite32 (0xFB21F000 + Offset, Value);
}

STATIC unsigned long long
BkyTouchNowUs (VOID *Context)
{
  (VOID)Context;
  return GetTimeInNanoSecond (GetPerformanceCounter ()) / 1000;
}

// v58 single bounded transfer. Inherits power/reset/pins/source clock;
// restores controller controls and CS even on a transfer failure. No DMA,
// IRQ registration, power/reset, flash command or storage write is involved.
STATIC VOID
BkyTouchTransportProbe (VOID)
{
  STATIC UINT8 Tx[5103];
  STATIC UINT8 Rx[5103];
  struct bky_spi_io Io = {NULL, BkyTouchSpiRead, BkyTouchSpiWrite, BkyTouchNowUs};
  struct bky_spi_progress Progress = {0};
  enum bky_spi_result Result;
  UINT32 Gate, Clock, Cs, Csr, Cr, En, Fifo, Mask, Version;
  UINT32 Status, Lock, Crc = 0, Nonzero = 0, Notff = 0;
  UINTN Index;
  UINTN DumpBytes, Byte, Count;
  CHAR8 Hex[65];
  CONST CHAR8 Digits[] = "0123456789abcdef";
  UINT64 Start;

  DEBUG ((DEBUG_WARN, "BKY TOUCH v58 transport probe begin\n"));
  Gate = MmioRead32 (0xFB21B1B8);
  Clock = MmioRead32 (0xFB21B2A8);
  // SPLL / 20 was read from the real v56 target: 83,558,400 Hz.
  if ((Gate & BIT10) == 0 || (Clock & 0xDF80) != 0x4980 ||
      MmioRead32 (0xFB228724) != 4 || MmioRead32 (0xFB228728) != 4 ||
      MmioRead32 (0xFB22872C) != 4 || MmioRead32 (0xFB228730) != 0 ||
      (MmioRead32 (0xFB22A04C) & BIT4) == 0 ||
      (MmioRead32 (0xEFB060DC) & BIT0) == 0) {
    DEBUG ((DEBUG_WARN, "BKY TOUCH transport skipped: resource guard gate=%08x clock=%08x\n", Gate, Clock));
    return;
  }
  Lock = (MmioRead32 (0xFF7CB02C) >> 12) & 15;
  if (Lock != 0) {
    DEBUG ((DEBUG_WARN, "BKY TOUCH transport skipped: lock27 already owned=%x\n", Lock));
    return;
  }
  Start = BkyTouchNowUs (NULL);
  Index = 0;
  do {
    MmioWrite32 (0xFF7CB024, 3 << 12); // Linux default AP master ID 1.
    Lock = (MmioRead32 (0xFF7CB02C) >> 12) & 15;
    if (Lock == 3) { break; }
    MicroSecondDelay (1);
  } while (++Index < 1000 && BkyTouchNowUs (NULL) - Start < 1000);
  if (Lock != 3) {
    DEBUG ((DEBUG_WARN, "BKY TOUCH lock27 timeout owner=%x\n", Lock));
    return;
  }

  Version = MmioRead32 (0xFB21FFE0);
  Status = MmioRead32 (0xFB21F01C);
  En = MmioRead32 (0xFB21F008);
  if (Version != 0x2600 || (Status & 0x15) != 1 || En != 0 ||
      (MmioRead32 (0xFB21F020) & BIT0) != 0) {
    DEBUG ((DEBUG_WARN, "BKY TOUCH transport skipped: controller guard version=%x sr=%x en=%x\n", Version, Status, En));
    MmioWrite32 (0xFF7CB028, 3 << 12);
    return;
  }
  Cs = MmioRead32 (0xFB22A0DC) & BIT17;
  Csr = MmioRead32 (0xFB21F000);
  Cr = MmioRead32 (0xFB21F004);
  Fifo = MmioRead32 (0xFB21F00C);
  Mask = MmioRead32 (0xFB21F010);
  MmioWrite32 (0xFB22A000, 0x00020002); // pin17 high, other pins masked.
  MicroSecondDelay (1);
  MmioWrite32 (0xFB21F010, 0x3FF); // mask v600 interrupts; polling only.
  MmioWrite32 (0xFB21F000, 0);
  MmioWrite32 (0xFB21F004, 0x00700040); // 8 bits, mode0, /4 = 20.8896MHz.
  MmioWrite32 (0xFB21F008, 1);
  ZeroMem (Tx, sizeof (Tx));
  ZeroMem (Rx, sizeof (Rx));
  Tx[0] = 0x20; // Novatek THP get-frame, exactly 5103 full-duplex bytes.
  MmioWrite32 (0xFB22A000, 0x00020000);
  NanoSecondDelay (200);
  Start = BkyTouchNowUs (NULL);
  Result = bky_spi_pio (&Io, Tx, Rx, sizeof (Rx), 100000, &Progress);
  Status = MmioRead32 (0xFB21F01C);
  MmioWrite32 (0xFB22A000, 0x00020002);
  MicroSecondDelay (1);
  MmioWrite32 (0xFB21F008, 0);
  // Drain only our received bytes after failure, bounded by FIFO capacity.
  for (Index = 0; Index < 256 && (MmioRead32 (0xFB21F01C) & BIT2); Index++) {
    MmioRead32 (0xFB21F018);
  }
  MmioWrite32 (0xFB21F000, Csr);
  MmioWrite32 (0xFB21F004, Cr);
  MmioWrite32 (0xFB21F00C, Fifo);
  MmioWrite32 (0xFB21F010, Mask);
  MmioWrite32 (0xFB21F008, En);
  MmioWrite32 (0xFB22A000, 0x00020000 | (Cs ? 2 : 0));
  MmioWrite32 (0xFF7CB028, 3 << 12);
  DEBUG ((DEBUG_WARN, "BKY TOUCH PIO result=%u tx=%u rx=%u us=%Lu sr=%x ris=%x restore_sr=%x lock=%x\n",
    Result, Progress.sent, Progress.received, BkyTouchNowUs (NULL) - Start,
    Status, Progress.raw_interrupt, MmioRead32 (0xFB21F01C), MmioRead32 (0xFF7CB02C)));
  if (Progress.received != 0) {
    gBS->CalculateCrc32 (Rx, Progress.received, &Crc);
    for (Index = 0; Index < Progress.received; Index++) {
      if (Rx[Index] != 0) { Nonzero++; }
      if (Rx[Index] != 255) { Notff++; }
    }
    DEBUG ((DEBUG_WARN, "BKY TOUCH frame bytes=%u crc32=%08x nonzero=%u notff=%u\n", Progress.received, Crc, Nonzero, Notff));
    DumpBytes = MIN (Progress.received, 64);
    // Full evidence only for the observed matrix header; invalid/idle data
    // stays short. This signature is inferred, not a full protocol checksum.
    if (Result == BKY_SPI_OK && (Rx[2] == 0x40 || Rx[2] == 0x41 || Rx[2] == 0x44) &&
        (UINT8)(Rx[2] + Rx[3] + Rx[4] + Rx[5]) == 0x40) {
      DumpBytes = Progress.received;
    }
    for (Index = 0; Index < DumpBytes; Index += 32) {
      Count = MIN (32, DumpBytes - Index);
      for (Byte = 0; Byte < Count; Byte++) {
        Hex[Byte*2] = Digits[Rx[Index+Byte] >> 4];
        Hex[Byte*2+1] = Digits[Rx[Index+Byte] & 15];
      }
      Hex[Count*2] = 0;
      DEBUG ((DEBUG_WARN, "BKY TOUCH frame[%04x]=%a\n", (UINT32)Index, Hex));
    }
  }
  DEBUG ((DEBUG_WARN, "BKY TOUCH v58 transport probe complete; controls restored\n"));
}
#endif
