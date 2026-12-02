// SPDX-License-Identifier: BSD-2-Clause-Patent
// Boot-services-only diagnostic. Read the real sectors; never consume requests
// or change boot/recovery records. The immutable first86 GPT identity is checked
// again before using any partition address.
STATIC VOID
BkyBootModeProbe (VOID)
{
  STATIC CONST CHAR16 *Names[] = { L"misc", L"rrecord", L"bootfail_info" };
  UINT8 *Raw;
  UINT8 *Sector;
  UINT8 *Entry;
  UINTN I, J, K, Page, Hit, NonzeroPages, PrintedPages;
  UINT64 First, Last;
  UINT32 Crc, Nonzero;
  CHAR8 Command[33];
  CHAR8 StatusText[33];
  EFI_STATUS Status;

  if (mBkyDiskHandle == NULL || mBkyDiskFaulted) { return; }
  Raw = AllocatePool (6 * 4096);
  if (Raw == NULL) { return; }
  Sector = Raw + 5 * 4096;
  Status = BkyDiskRead (&mBkyDisk, mBkyMedia.MediaId, 1, 5 * 4096, Raw);
  if (EFI_ERROR (Status) || !BkyValidateDiskGpt (Raw, Raw + 4096)) {
    BkyPlatformTrace ("BKY BOOTMODE read-only probe: GPT identity rejected status=%r\n", Status);
    FreePool (Raw);
    return;
  }
  for (I = 0; I < ARRAY_SIZE (Names); I++) {
    for (J = 0; J < 86; J++) {
      Entry = Raw + 4096 + J * 128;
      if (StrnCmp ((CHAR16 *)(VOID *)(Entry + 56), Names[I], 36) != 0) { continue; }
      First = ReadUnaligned64 ((UINT64 *)(VOID *)(Entry + 32));
      Last = ReadUnaligned64 ((UINT64 *)(VOID *)(Entry + 40));
      if (First > Last || Last > mBkyMedia.LastBlock) { break; }
      Status = BkyDiskRead (&mBkyDisk, mBkyMedia.MediaId, First, 4096, Sector);
      if (EFI_ERROR (Status)) {
        BkyPlatformTrace ("BKY BOOTMODE read-only: name=%s lba=%Lu status=%r\n", Names[I], First, Status);
        break;
      }
      Crc = 0;
      Status = gBS->CalculateCrc32 (Sector, 4096, &Crc);
      Nonzero = 0;
      for (K = 0; K < 2048; K++) { if (Sector[K] != 0) { Nonzero++; } }
      for (K = 0; K < 32; K++) {
        Command[K] = (Sector[K] >= 32 && Sector[K] <= 126) ? (CHAR8)Sector[K] : '.';
        StatusText[K] = (Sector[32 + K] >= 32 && Sector[32 + K] <= 126) ? (CHAR8)Sector[32 + K] : '.';
      }
      Command[32] = StatusText[32] = 0;
      BkyPlatformTrace ("BKY BOOTMODE read-only: name=%s lba=%Lu crc4k=%08x crc-status=%r nonzero2k=%u command32=[%a] status32=[%a]; no record writes\n",
        Names[I], First, Crc, Status, Nonzero, Command, StatusText);
      // Only the identity-checked 2MiB misc partition is scanned further.
      // A marker is evidence of bytes, not proof that they are an active BCB.
      if (I == 0 && Last - First + 1 == 512) {
        Hit = NonzeroPages = PrintedPages = 0;
        for (Page = 0; Page < 512; Page++) {
          if (Page != 0) {
            Status = BkyDiskRead (&mBkyDisk, mBkyMedia.MediaId, First + Page, 4096, Sector);
            if (EFI_ERROR (Status)) { break; }
          }
          Nonzero = 0;
          for (K = 0; K < 4096; K++) { if (Sector[K] != 0) { Nonzero++; } }
          if (Nonzero != 0) {
            NonzeroPages++;
            if (PrintedPages++ < 8) {
              gBS->CalculateCrc32 (Sector, 4096, &Crc);
              BkyPlatformTrace ("BKY BOOTMODE misc nonzero-page: offset=%Lx bytes=%u crc4k=%08x; read only\n",
                (UINT64)Page * 4096, Nonzero, Crc);
            }
          }
          for (K = 0; K + 15 <= 4096; K++) {
            if (CompareMem (Sector + K, "boot-erecovery", 14) == 0 ||
                CompareMem (Sector + K, "boot-recovery", 13) == 0) {
              Hit++;
              if (Hit <= 16) {
                BkyPlatformTrace ("BKY BOOTMODE misc request-marker: offset=%Lx type=%a; bytes only, no request consumption\n",
                  (UINT64)Page * 4096 + K, Sector[K + 5] == 'e' ? "boot-erecovery" : "boot-recovery");
              }
            }
          }
        }
        BkyPlatformTrace ("BKY BOOTMODE misc full-scan: pages=%Lu nonzero-pages=%Lu request-markers=%Lu status=%r; no partition writes\n",
          (UINT64)Page, (UINT64)NonzeroPages, (UINT64)Hit, Status);
      }
      break;
    }
  }
  FreePool (Raw);
}
