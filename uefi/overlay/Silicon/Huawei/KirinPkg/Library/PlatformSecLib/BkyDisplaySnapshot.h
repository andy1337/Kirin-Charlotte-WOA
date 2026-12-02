// SPDX-License-Identifier: BSD-2-Clause-Patent
// Captured charlotte DT plus soc_media1_crg_interface.h / soc_dpu_define.h.
// Read-only, early MMU-off snapshot. No clock/reset/SMMU writes.
#include "BkyDisplaySceneState.h"
#include "BkyDisplayDirectFormat.h"
STATIC VOID
BkyDisplaySnapshot (BKY_DISPLAY_HANDOFF *Handoff)
{
  CONST UINTN Crg = 0xE8D01000;
  CONST UINTN Dpu = 0xE8800000;
  CONST UINT32 SceneOffsets[4] = {0x35400, 0x34400, 0x33A00, 0x33000};
  CONST UINT32 Fields[] = {0x1A0,0x1AC,0x1DC,0x1E0,0x1E4,0x1E8,0x1EC,0x1F0,0x1F4,0x1F8,
                          0x1B4,0x1BC,0x1D0,0x1D4};
  UINT32 Clocks, Resets, Layers, Value;
  UINT32 Values[ARRAY_SIZE (Fields)];
  UINTN Scene, Layer, Field, Base;
  CHAR8 Text[144];
  if (Handoff != NULL) { Handoff->Magic = 0; }
  BkySecWrite ("BKY DISPLAY CRG read begin: clock=E8D0101C reset=E8D01038\n");
  Clocks = MmioRead32 (Crg + 0x1C);
  Resets = MmioRead32 (Crg + 0x38);
  AsciiSPrint (Text, sizeof (Text), "BKY DISPLAY CRG read end: clocks=%08x resets=%08x\n", Clocks, Resets);
  BkySecWrite (Text);
  // QIC cfg, DSS core part/disp0, data, vivobus and TCU; DSS/QIC resets released.
  if ((Clocks & 0x3408C) != 0x3408C || (Resets & 0xF) != 0) {
    BkySecWrite ("BKY DISPLAY snapshot skipped: inherited clock/reset gate not satisfied\n");
    return;
  }
  for (Scene = 0; Scene < 4; Scene++) {
    Base = Dpu + SceneOffsets[Scene];
    AsciiSPrint (Text, sizeof (Text), "BKY DISPLAY DM begin: scene=%u base=%lx\n", (UINT32)Scene, (UINT64)Base);
    BkySecWrite (Text);
    Layers = MmioRead32 (Base + 0x58) & 0xFF;
    AsciiSPrint (Text, sizeof (Text), "BKY DISPLAY DM layers: scene=%u count=%u\n", (UINT32)Scene, Layers);
    BkySecWrite (Text);
    if (Layers > 32) { BkySecWrite ("BKY DISPLAY DM invalid layer count; skip\n"); continue; }
    // Bounded diagnostics: first four layers, never write/freeze hardware state.
    for (Layer = 0; Layer < Layers && Layer < 4; Layer++) {
      for (Field = 0; Field < ARRAY_SIZE (Fields); Field++) {
        AsciiSPrint (Text, sizeof (Text), "BKY DISPLAY field begin: scene=%u layer=%u off=%03x\n",
          (UINT32)Scene, (UINT32)Layer, Fields[Field]);
        BkySecWrite (Text);
        Value = MmioRead32 (Base + 0x80 * Layer + Fields[Field]);
        Values[Field] = Value;
        AsciiSPrint (Text, sizeof (Text), "BKY DISPLAY field end: scene=%u layer=%u off=%03x value=%08x\n",
          (UINT32)Scene, (UINT32)Layer, Fields[Field], Value);
        BkySecWrite (Text);
      }
      // One evidence-backed mode only. Refuse any different address/layout/FBC.
      if (Handoff != NULL && Scene == 0 && Layer == 0 && Layers == 1 &&
          Values[0] == 0x072F0AEF && Values[1] == 0x02000D00 && Values[2] == 0 &&
          Values[3] == 0x34380000 && Values[4] == 0 && Values[5] == 0 && Values[6] == 0 &&
          Values[7] == 11200 && Values[8] == 0 && Values[9] == 0) {
        Handoff->Version = 1;
        Handoff->Base = 0x34380000;
        Handoff->Size = 11200ULL * 1840;
        Handoff->Width = 2800; Handoff->Height = 1840;
        Handoff->Stride = 11200; Handoff->DmaFormat = 0xD;
        Handoff->Magic = BKY_DISPLAY_MAGIC;
        BkySecWrite ("BKY DISPLAY handoff recorded: linear ABGR8888 candidate 2800x1840\n");
        BkyDisplaySceneStateSnapshot ();
      }
    }
  }
  BkyDisplayDirectFormat (Handoff);
  BkySecWrite ("BKY DISPLAY snapshot end: DM configuration candidates, not validated scanout\n");
}
