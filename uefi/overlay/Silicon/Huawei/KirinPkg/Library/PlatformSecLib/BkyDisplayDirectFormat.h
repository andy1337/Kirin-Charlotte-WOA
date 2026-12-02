// SPDX-License-Identifier: BSD-2-Clause-Patent
// v55 one-boot direct-DM request, NOT an active-format ACK. No frame trigger.
#ifndef BKY_DISPLAY_DIRECT_FORMAT_H
#define BKY_DISPLAY_DIRECT_FORMAT_H
STATIC CONST struct { UINTN Address; UINT32 Expected; } mBkyDirectGuards[] = {
  {0xE8835400, 0x00000000},
  {0xE8835404, 0x00000000},
  {0xE8835408, 0x00000000},
  {0xE883540C, 0x00000000},
  {0xE8835410, 0x00000000},
  {0xE8835414, 0x00000000},
  {0xE8835418, 0x00000000},
  {0xE883541C, 0x00000000},
  {0xE8835420, 0x00000000},
  {0xE8835424, 0x00000000},
  {0xE8835428, 0x00000000},
  {0xE883542C, 0x00000000},
  {0xE8835430, 0x00000000},
  {0xE8835434, 0x00000000},
  {0xE8835438, 0x00000000},
  {0xE883543C, 0x00000000},
  {0xE8835440, 0x00000000},
  {0xE8835444, 0x00000000},
  {0xE8835448, 0x00000000},
  {0xE883544C, 0x00000000},
  {0xE8835450, 0x00000000},
  {0xE8835454, 0x00010000},
  {0xE8835458, 0x01010001},
  {0xE883545C, 0x00000000},
  {0xE8835460, 0x0AEF072F},
  {0xE8835464, 0x0AEF0000},
  {0xE8835468, 0x072F0000},
  {0xE883546C, 0x00000000},
  {0xE8835470, 0x0A0107FF},
  {0xE8835474, 0x0000001F},
  {0xE8835478, 0x00000000},
  {0xE883547C, 0x00000000},
  {0xE8835480, 0x00000000},
  {0xE8835484, 0x00000000},
  {0xE8835488, 0x00000000},
  {0xE883548C, 0x00000000},
  {0xE8835490, 0x00000000},
  {0xE8835494, 0x00000000},
  {0xE8835498, 0x00000000},
  {0xE883549C, 0x00000000},
  {0xE88354A0, 0x00000000},
  {0xE88354A4, 0x00000000},
  {0xE88354A8, 0x00000000},
  {0xE88354AC, 0x00000000},
  {0xE88354B0, 0x00000000},
  {0xE88354B4, 0x00000000},
  {0xE88354B8, 0x00000000},
  {0xE88354BC, 0x00000000},
  {0xE88354C0, 0x00000000},
  {0xE88354C4, 0x00000000},
  {0xE88354C8, 0x00000000},
  {0xE88354CC, 0x00000000},
  {0xE88354D0, 0x00000000},
  {0xE88354D4, 0x00000000},
  {0xE88354D8, 0x00000000},
  {0xE88354DC, 0x00000000},
  {0xE88354E0, 0x00000000},
  {0xE88354E4, 0x00000000},
  {0xE88354E8, 0x00000000},
  {0xE88354EC, 0x00000000},
  {0xE88354F0, 0x00000000},
  {0xE88354F4, 0x00000000},
  {0xE88354F8, 0x00000000},
  {0xE88354FC, 0x00000000},
  {0xE8835500, 0x00000000},
  {0xE8835504, 0x00000000},
  {0xE8835508, 0x00000000},
  {0xE883550C, 0x00000000},
  {0xE8835510, 0x00000000},
  {0xE8835514, 0x00000000},
  {0xE8835518, 0x00000000},
  {0xE883551C, 0x00000000},
  {0xE8835520, 0x00000000},
  {0xE8835524, 0x00000000},
  {0xE8835528, 0x00000000},
  {0xE883552C, 0x00000000},
  {0xE8835530, 0x00000000},
  {0xE8835534, 0x00000000},
  {0xE8835538, 0x00000000},
  {0xE883553C, 0x00000000},
  {0xE8835540, 0x0AEF072F},
  {0xE8835544, 0x0AEF072F},
  {0xE8835548, 0x011F0C1F},
  {0xE883554C, 0x00002739},
  {0xE8835550, 0x00000000},
  {0xE8835554, 0x00000000},
  {0xE8835558, 0x00000000},
  {0xE883555C, 0x00000000},
  {0xE8835560, 0x00000000},
  {0xE8835564, 0x00000000},
  {0xE8835568, 0x00000000},
  {0xE883556C, 0x00000000},
  {0xE8835570, 0x0AEF072F},
  {0xE8835574, 0x03A7072F},
  {0xE8835578, 0x011F0E1F},
  {0xE883557C, 0x00002727},
  {0xE8835580, 0x00000000},
  {0xE8835584, 0x00000000},
  {0xE8835588, 0x00000000},
  {0xE883558C, 0x00000000},
  {0xE8835590, 0x03A7072F},
  {0xE8835594, 0x2701001F},
  {0xE8835598, 0x00000000},
  {0xE883559C, 0x00000000},
  {0xE88355A0, 0x072F0AEF},
  {0xE88355A4, 0x00000000},
  {0xE88355A8, 0x00000000},
  {0xE88355AC, 0x02000D00},
  {0xE88355B0, 0x00000000},
  {0xE88355B4, 0x0000020D},
  {0xE88355B8, 0x00000000},
  {0xE88355BC, 0x00000AA8},
  {0xE88355C0, 0x00000000},
  {0xE88355C4, 0x072F0AEF},
  {0xE88355C8, 0x04002000},
  {0xE88355CC, 0x00000000},
  {0xE88355D0, 0x18000020},
  {0xE88355D4, 0x000FF3FC},
  {0xE88355D8, 0x00000000},
  {0xE88355DC, 0x00000000},
  {0xE88355E0, 0x34380000},
  {0xE88355E4, 0x00000000},
  {0xE88355E8, 0x00000000},
  {0xE88355EC, 0x00000000},
  {0xE88355F0, 0x00002BC0},
  {0xE88355F4, 0x00000000},
  {0xE88355F8, 0x00000000},
  {0xE88355FC, 0x00000000},
  {0xE8835600, 0x000A0207},
  {0xE8835604, 0x00000000},
  {0xE8835608, 0x00000000},
  {0xE883560C, 0x00000000},
  {0xE8835610, 0x00020000},
  {0xE8835614, 0x00200501},
  {0xE8835618, 0x00000000},
  {0xE883561C, 0x00000000},
  {0xE8812004, 0x00000018},
  {0xE8812008, 0x00000C00},
  {0xE881200C, 0x00000000},
  {0xE8812010, 0x00000000},
  {0xE8840400, 0x00000001},
  {0xE8840404, 0x00000001},
  {0xE884041C, 0x00000000},
  {0xE8840424, 0x00000000},
  {0xE8840428, 0x00000000},
};
STATIC VOID
BkyDisplayDirectFormat (BKY_DISPLAY_HANDOFF *H)
{
  UINTN I, Pass;
  UINT32 Dma, Ov;
  CHAR8 Text[192];
  if (H == NULL || H->Magic != BKY_DISPLAY_MAGIC || H->Version != 1 ||
      H->Base != 0x34380000 || H->Size != 20608000 || H->Width != 2800 ||
      H->Height != 1840 || H->Stride != 11200 || H->DmaFormat != 0xD) {
    BkySecWrite ("BKY direct-format: descriptor mismatch; no writes\n"); return;
  }
  // Recheck CRG before any DPU access. These are inherited-access guards,
  // not a promise that asynchronous hardware bus faults are recoverable.
  if ((MmioRead32 (0xE8D0101C) & 0x3408C) != 0x3408C ||
      (MmioRead32 (0xE8D01038) & 0xF) != 0) {
    BkySecWrite ("BKY direct-format: CRG mismatch; no DPU access/writes\n"); return;
  }
  // Full v54 prefix, including opaque words, plus exact CMD/DACC tuple.
  // Two matching passes reduce races; they do NOT create an atomic snapshot.
  for (Pass = 0; Pass < 2; Pass++) {
    for (I = 0; I < ARRAY_SIZE (mBkyDirectGuards); I++) {
      if (MmioRead32 (mBkyDirectGuards[I].Address) != mBkyDirectGuards[I].Expected) {
        AsciiSPrint (Text, sizeof(Text), "BKY direct-format: guard mismatch address=%lx pass=%u; no writes\n",
          (UINT64)mBkyDirectGuards[I].Address, (UINT32)Pass);
        BkySecWrite (Text); return;
      }
    }
    MemoryFence ();
  }
  BkySecWrite ("BKY direct-format REQUEST: DMA 02000D00->02000500 OV 0000020D->00000205; no frame trigger\n");
  MmioWrite32 (0xE88355AC, (0x02000D00U & ~0xFF00U) | 0x0500U);
  MmioWrite32 (0xE88355B4, (0x0000020DU & ~0xFFU) | 0x05U);
  MemoryFence ();
  Dma = MmioRead32 (0xE88355AC); Ov = MmioRead32 (0xE88355B4);
  AsciiSPrint (Text, sizeof(Text), "BKY direct-format READBACK: dma=%08x ov=%08x; NOT active ACK\n", Dma, Ov);
  BkySecWrite (Text);
  if (Dma == 0x02000500 && Ov == 0x00000205) {
    H->DmaFormat = 5; MemoryFence ();
    BkySecWrite ("BKY direct-format: requested/readback BGRX descriptor; optical verification required\n"); return;
  }
  BkySecWrite ("BKY direct-format: readback failed; rollback BOTH fields\n");
  MmioWrite32 (0xE88355AC, 0x02000D00);
  MmioWrite32 (0xE88355B4, 0x0000020D);
  MemoryFence ();
  Dma = MmioRead32 (0xE88355AC); Ov = MmioRead32 (0xE88355B4);
  AsciiSPrint (Text, sizeof(Text), "BKY direct-format rollback READBACK: dma=%08x ov=%08x; NOT active ACK\n", Dma, Ov);
  BkySecWrite (Text);
  if (Dma != 0x02000D00 || Ov != 0x0000020D) {
    H->Magic = 0; MemoryFence ();
    BkySecWrite ("BKY direct-format: rollback uncertain; invalidate handoff, suppress GOP\n");
  } else {
    BkySecWrite ("BKY direct-format: rollback readback restored; retain RGBA descriptor\n");
  }
}
#endif
