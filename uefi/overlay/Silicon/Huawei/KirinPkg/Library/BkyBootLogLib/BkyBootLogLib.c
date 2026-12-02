// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyBootLogLib.h>

typedef struct {
  UINT32 Magic;
  UINT32 PreviousStart;
  UINT32 PreviousEnd;
  UINT32 Start;
  UINT32 End;
} VENDOR_LOG;
typedef struct { UINT32 First; UINT32 Last; } SPAN;
STATIC_ASSERT (sizeof (VENDOR_LOG) == 20, "vendor log header");

STATIC UINTN
Spans (UINT32 Start, UINT32 End, UINT32 Size, SPAN Result[2])
{
  if (Start == End) { return 0; }
  Result[0] = (SPAN){Start, End >= Start ? End : Size};
  if (End >= Start || End == sizeof (VENDOR_LOG)) { return 1; }
  Result[1] = (SPAN){sizeof (VENDOR_LOG), End};
  return 2;
}

UINTN
BkyBootLogAppend (VOID *Region, UINTN RegionSize, CONST UINT8 *Data,
                  UINTN Count, BKY_BOOT_LOG_FLUSH Flush)
{
  volatile VENDOR_LOG *Header = Region;
  UINT8 *Bytes = Region;
  SPAN Current[2], Previous[2];
  UINT32 Start, End, PreviousStart, PreviousEnd, Limit;
  UINTN C, P, I, J;
  if (Region == NULL || Data == NULL || Flush == NULL || Count == 0 ||
      ((UINTN)Region & 3) != 0 || RegionSize <= sizeof (VENDOR_LOG) + 1 ||
      RegionSize > 0x100000) { return 0; }
  if (Header->Magic != 0x5A5A5A5A && Header->Magic != 0x43474244) { return 0; }
  Start = Header->Start;
  End = Header->End;
  PreviousStart = Header->PreviousStart;
  PreviousEnd = Header->PreviousEnd;
  if (Start < 20 || End < 20 || PreviousStart < 20 || PreviousEnd < 20 ||
      Start >= RegionSize || End >= RegionSize ||
      PreviousStart >= RegionSize || PreviousEnd >= RegionSize) { return 0; }
  C = Spans (Start, End, (UINT32)RegionSize, Current);
  P = Spans (PreviousStart, PreviousEnd, (UINT32)RegionSize, Previous);
  for (I = 0; I < C; I++) {
    for (J = 0; J < P; J++) {
      if (Current[I].First < Previous[J].Last &&
          Previous[J].First < Current[I].Last) { return 0; }
    }
  }
  // Stay linear, preserve the final byte and a sentinel before a wrapped
  // current stream. Never turn equal start/end into an ambiguous full ring.
  Limit = (UINT32)RegionSize - 1;
  if (Start > End && Limit >= Start) { Limit = Start - 1; }
  for (I = 0; I < P; I++) {
    if (Previous[I].First <= End && End < Previous[I].Last) { return 0; }
    if (Previous[I].First >= End && Previous[I].First < Limit) {
      Limit = Previous[I].First;
    }
  }
  if (Limit <= End) { return 0; }
  if (Count > Limit - End) { Count = Limit - End; }
  for (I = 0; I < Count; I++) { Bytes[End + I] = Data[I]; }
  Flush (Bytes + End, Count);
  Header->End = End + (UINT32)Count;
  Flush ((VOID *)&Header->End, sizeof (Header->End));
  return Count;
}
