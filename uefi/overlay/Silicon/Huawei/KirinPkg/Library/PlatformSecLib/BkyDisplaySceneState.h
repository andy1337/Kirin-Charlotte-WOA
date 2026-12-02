// SPDX-License-Identifier: BSD-2-Clause-Patent
// Charlotte scene-0 metadata only. No command publication, pointer following,
// interrupt acknowledgement, clock/reset changes, or frame-trigger writes.
// Caller must already have checked the inherited CRG and single-layer tuple.
STATIC VOID
BkyDisplaySceneStateSnapshot (VOID)
{
  CONST UINTN Registers[] = {
    0xE8835400, 0xE8835404, 0xE8835458,
    0xE8812004, 0xE8812008, 0xE881200C, 0xE8812010,
    0xE8840400, 0xE8840404, 0xE884041C, 0xE8840424, 0xE8840428
  };
  CONST UINTN Repeat[] = {0xE8835400, 0xE8835404, 0xE8812008, 0xE8812010};
  CONST UINTN Original[] = {0, 1, 4, 6};
  UINT32 Values[ARRAY_SIZE (Registers)];
  UINT32 Prefix[0x220 / sizeof (UINT32)];
  UINT32 Value;
  UINTN Index;
  BOOLEAN Equal = TRUE;
  CHAR8 Text[144];
  BkySecWrite ("BKY DPU state: read-only fixed scene0; no pointer dereference/no writes\n");
  for (Index = 0; Index < ARRAY_SIZE (Registers); Index++) {
    AsciiSPrint (Text, sizeof (Text), "BKY DPU state read begin: address=%lx\n", (UINT64)Registers[Index]);
    BkySecWrite (Text);
    Values[Index] = MmioRead32 (Registers[Index]);
    AsciiSPrint (Text, sizeof (Text), "BKY DPU state read end: address=%lx value=%08x\n",
      (UINT64)Registers[Index], Values[Index]);
    BkySecWrite (Text);
  }
  BkySecWrite ("BKY DPU DM prefix begin: 0x220 bytes, scene0 globals and layer0 only\n");
  for (Index = 0; Index < ARRAY_SIZE (Prefix); Index++) {
    Prefix[Index] = MmioRead32 (0xE8835400 + Index * sizeof (UINT32));
  }
  for (Index = 0; Index < ARRAY_SIZE (Prefix); Index += 4) {
    AsciiSPrint (Text, sizeof (Text), "BKY DPU DM +%03x: %08x %08x %08x %08x\n",
      (UINT32)(Index * sizeof (UINT32)), Prefix[Index], Prefix[Index + 1], Prefix[Index + 2], Prefix[Index + 3]);
    BkySecWrite (Text);
  }
  for (Index = 0; Index < ARRAY_SIZE (Repeat); Index++) {
    Value = MmioRead32 (Repeat[Index]);
    if (Value != Values[Original[Index]]) { Equal = FALSE; }
    AsciiSPrint (Text, sizeof (Text), "BKY DPU state bracket: address=%lx before=%08x after=%08x\n",
      (UINT64)Repeat[Index], Values[Original[Index]], Value);
    BkySecWrite (Text);
  }
  AsciiSPrint (Text, sizeof (Text), "BKY DPU state end: brackets-equal=%u; not an atomic snapshot or a submission ACK\n",
    (UINT32)Equal);
  BkySecWrite (Text);
}
