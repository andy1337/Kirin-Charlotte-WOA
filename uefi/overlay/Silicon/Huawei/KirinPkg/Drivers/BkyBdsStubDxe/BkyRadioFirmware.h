// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_RADIO_FIRMWARE_H
#define BKY_RADIO_FIRMWARE_H
#include "BkyRadioWrites.inc"
#include "bfgx-codec.h"

STATIC CONST EFI_GUID mRadioFileGuids[] = {
  {0xb7828401,0x6f54,0x4b84,{0xa1,0xb2,0x04,0x00,0x00,0x00,0x00,0x01}},
  {0xb7828402,0x6f54,0x4b84,{0xa1,0xb2,0x04,0x00,0x00,0x00,0x00,0x02}},
  {0xb7828403,0x6f54,0x4b84,{0xa1,0xb2,0x04,0x00,0x00,0x00,0x00,0x03}},
  {0xb7828404,0x6f54,0x4b84,{0xa1,0xb2,0x04,0x00,0x00,0x00,0x00,0x04}},
  {0xb7828405,0x6f54,0x4b84,{0xa1,0xb2,0x04,0x00,0x00,0x00,0x00,0x05}}
};

STATIC VOID BkyRadioDownloadProgress (VOID *Context, unsigned Ack, unsigned Total)
{
  (VOID)Context;
  BkyServiceInheritedApWatchdog ();
  if ((Ack & 0xFFFF) == 0 || Ack == Total)
    DEBUG ((DEBUG_WARN, "BKY RADIO v89 download ack=%u/%u\n", Ack, Total));
}

STATIC EFI_STATUS BkyRadioReadFile (UINTN Which, VOID **Data, UINTN Expected)
{
  EFI_HANDLE *Handles = NULL;
  EFI_FIRMWARE_VOLUME2_PROTOCOL *Fv;
  UINTN Count = 0, Size;
  UINT32 Authentication;
  EFI_STATUS Status;
  *Data = NULL;
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiFirmwareVolume2ProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) return Status;
  Status = EFI_NOT_FOUND;
  for (UINTN I = 0; I < Count; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiFirmwareVolume2ProtocolGuid, (VOID **)&Fv))) continue;
    Size = 0;
    Status = Fv->ReadSection (Fv, (EFI_GUID *)&mRadioFileGuids[Which], EFI_SECTION_RAW, 0, Data, &Size, &Authentication);
    if (EFI_ERROR (Status)) continue;
    if (Size != Expected) { FreePool (*Data); *Data = NULL; Status = EFI_BAD_BUFFER_SIZE; }
    break;
  }
  FreePool (Handles);
  DEBUG ((DEBUG_WARN, "BKY RADIO v89 FV file=%u expected=%u status=%r\n", (UINT32)Which, (UINT32)Expected, Status));
  return Status;
}

STATIC int BkyRadioChipWrite (CONST struct bky_rom_io *Io, UINT32 Address, UINT32 Value)
{
  CHAR8 Command[80];
  AsciiSPrint (Command, sizeof (Command), "WRITEM 2 0x%x 0x%x ", Address, Value);
  int Status = bky_rom_command (Io, Command);
  if (!Status) Status = bky_rom_wait (Io, 'G');
  DEBUG ((DEBUG_WARN, "BKY RADIO v89 chip write address=%08x value=%04x result=%d\n", Address, Value, Status));
  return Status;
}

STATIC int BkyRadioLoadRam (CONST struct bky_rom_io *Io, UINT32 Address, CONST UINT8 *Data, UINT32 Bytes)
{
  CHAR8 Command[80];
  UINT8 Readback[32];
  UINT32 Verify = Bytes < sizeof (Readback) ? Bytes : sizeof (Readback);
  unsigned Ack = 0;
  AsciiSPrint (Command, sizeof (Command), "FILES 0x%x ", Address);
  int Status = bky_rom_command (Io, Command);
  if (!Status) Status = bky_rom_wait (Io, 'C');
  if (!Status) Status = bky_rom_download (Io, Data, Bytes, &Ack);
  DEBUG ((DEBUG_WARN, "BKY RADIO v89 RAM address=%08x bytes=%u ack=%u result=%d\n", Address, Bytes, Ack, Status));
  if (Status) return Status;
  // Both ends must read back correctly before register setup/execution.
  for (UINTN I = 0; I < 2; I++) {
    UINT32 Offset = I ? Bytes - Verify : 0;
    AsciiSPrint (Command, sizeof (Command), "READM 0x%x %u ", Address + Offset, Verify);
    Status = bky_rom_command (Io, Command);
    if (!Status) Status = bky_rom_read (Io, Readback, Verify);
    if (!Status && CompareMem (Readback, Data + Offset, Verify)) Status = -31;
    DEBUG ((DEBUG_WARN, "BKY RADIO v89 verify address=%08x result=%d\n", Address + Offset, Status));
    if (Status) return Status;
  }
  return 0;
}

struct BKY_RADIO_RUNTIME_RESULT { UINT32 PfInit, BtInit, Calibration, Hci, Frames, ResetOk, VersionOk, FeaturesOk; };
STATIC VOID BkyRadioRuntimeFrame (VOID *Context, UINT8 Channel, CONST UINT8 *Payload, UINT32 Length)
{
  struct BKY_RADIO_RUNTIME_RESULT *R = Context;
  R->Frames++;
  if (Channel == 0 && Length == 1 && Payload[0] == 0) R->PfInit++;
  if (Channel == 0 && Length == 1 && Payload[0] == 1) R->BtInit++;
  if (Channel == 0x12 && Length == 492) R->Calibration++;
  if (Channel == 1 && bky_bt_h4_valid (Payload, Length, 1)) {
    R->Hci++;
    if (Length >= 7 && Payload[0] == 4 && Payload[1] == 0x0E && Payload[6] == 0) {
      UINT16 Opcode = Payload[4] | ((UINT16)Payload[5] << 8);
      if (Opcode == 0x0C03 && Length == 7) R->ResetOk++;
      if (Opcode == 0x1001 && Length == 15) R->VersionOk++;
      if (Opcode == 0x1003 && Length == 15) R->FeaturesOk++;
    }
  }
  if (R->Frames <= 24 || Channel == 1 || Channel == 0 || Channel == 0x12) {
    DEBUG ((DEBUG_WARN, "BKY RADIO v89 runtime frame channel=%02x bytes=%u:", Channel, Length));
    for (UINT32 I = 0; I < Length && I < 32; I++) DEBUG ((DEBUG_WARN, " %02x", Payload[I]));
    DEBUG ((DEBUG_WARN, "\n"));
  }
}

STATIC VOID BkyRadioRuntimePoll (CONST struct bky_rom_io *Io, struct bky_bfgx_parser *Parser,
                                struct BKY_RADIO_RUNTIME_RESULT *Result, UINT32 Milliseconds)
{
  UINT8 Buffer[128];
  unsigned Done, Total = 0;
  int Status = 0;
  for (UINT32 I = 0; I < Milliseconds * 10; I++) {
    Status = bky_uart_receive (&Io->uart, Buffer, sizeof (Buffer), sizeof (Buffer), &Done);
    if (Status) break;
    if (Done) {
      if (Total < 128) {
        DEBUG ((DEBUG_WARN, "BKY RADIO v89 runtime raw:"));
        for (unsigned J = 0; J < Done && J < 32; J++) DEBUG ((DEBUG_WARN, " %02x", Buffer[J]));
        DEBUG ((DEBUG_WARN, "\n"));
      }
      Total += Done;
      bky_bfgx_feed (Parser, Buffer, Done, BkyRadioRuntimeFrame, Result);
    }
    if (I % 1000 == 0) BkyServiceInheritedApWatchdog ();
    MicroSecondDelay (100);
  }
  DEBUG ((DEBUG_WARN, "BKY RADIO v89 runtime poll bytes=%u result=%d raw=%08x frames=%u rejected=%u\n",
    Total, Status, Io->uart.read (Io->uart.context, 0x20), Parser->frames, Parser->rejected));
}

STATIC int BkyRadioFirmwareTest (VOID *Context, CONST struct bky_uart_io *Uart,
                                struct bky_radio_rom_result *Rom)
{
  struct bky_rom_io Io = {*Uart, Context, BkyRadioApbDelay, BkyRadioDownloadProgress};
  VOID *Files[3] = {NULL, NULL, NULL};
  UINTN Sizes[] = {1095192, 862332, 2120};
  struct bky_bfgx_parser Parser;
  struct BKY_RADIO_RUNTIME_RESULT Runtime = {0};
  int Status = -30;
  if (Rom->received != 33 || CompareMem (Rom->response, "Hi1105V100R001C01B001", 21)) return -20;
  for (UINTN I = 0; I < 3; I++) {
    BkyServiceInheritedApWatchdog ();
    if (EFI_ERROR (BkyRadioReadFile (I, &Files[I], Sizes[I]))) goto Done;
  }
  // v86 observed 'a' at 2 Mbps but no completion after switching to 8M.
  // Retain the hardware-verified ROM rate; no baud command is needed to load.
  // All following addresses are private radio RAM/registers accessed by its
  // documented ROM protocol, never AP physical MMIO. Both local RAM mappings
  // must pass readback. No radio nonvolatile-storage command exists here.
  Status = BkyRadioChipWrite (&Io, mRadioWrites[0].Address, mRadioWrites[0].Value);
  MicroSecondDelay (5000);
  if (!Status) Status = BkyRadioChipWrite (&Io, mRadioWrites[1].Address, mRadioWrites[1].Value);
  if (!Status) Status = BkyRadioLoadRam (&Io, 0x00040000, Files[0], (UINT32)Sizes[0]);
  if (!Status) Status = BkyRadioLoadRam (&Io, 0x20006000, Files[1], (UINT32)Sizes[1]);
  if (!Status) Status = BkyRadioLoadRam (&Io, 0x2003F7B0, Files[2], 16);
  if (!Status) Status = BkyRadioLoadRam (&Io, 0x2003F7C0, (UINT8 *)Files[2] + 16, 56);
  if (!Status) Status = BkyRadioLoadRam (&Io, 0x2003F800, (UINT8 *)Files[2] + 72, 2048);
  for (UINTN I = 2; !Status && I < ARRAY_SIZE (mRadioWrites); I++) {
    // The source marks these as WCPU RF peripheral accesses. UART-only
    // board power intentionally leaves W_SYS off; v84 got no ROM completion
    // at 40040020. Keep this trial within AON until runtime is established.
    if (mRadioWrites[I].Address >= 0x40000000 && mRadioWrites[I].Address < 0x48000000) {
      DEBUG ((DEBUG_WARN, "BKY RADIO v89 defer WCPU-domain write=%08x; UART B_SYS-only power\n", mRadioWrites[I].Address));
      continue;
    }
    // The vendor inserts BUCK_MODE immediately before the final clear.
    if (I + 1 == ARRAY_SIZE (mRadioWrites)) Status = BkyRadioChipWrite (&Io, 0x50001850, 0);
    if (!Status) Status = BkyRadioChipWrite (&Io, mRadioWrites[I].Address, mRadioWrites[I].Value);
  }
  if (Status) goto Done;
  Status = bky_rom_command (&Io, "QUIT ");
  DEBUG ((DEBUG_WARN, "BKY RADIO v89 QUIT result=%d\n", Status));
  if (Status) goto Done;
  bky_bfgx_init (&Parser);
  BkyRadioRuntimePoll (&Io, &Parser, &Runtime, 1000);
  if (!Runtime.PfInit && !Runtime.Frames) {
    // The only alternate is the actually observed native firmware rate.
    // We own this UART from cold power and all interrupts are masked. Record
    // stale bytes/errors, stop RX, drain it boundedly, clear UART error status
    // using the vendor INT_CLR register, and restart at the native 8 Mbps.
    unsigned Drained = 0;
    DEBUG ((DEBUG_WARN, "BKY RADIO v89 retune begin status=%08x raw=%08x\n",
      Uart->read (Uart->context, 0x14), Uart->read (Uart->context, 0x20)));
    Uart->write (Uart->context, 0x28, 0xFFFF0000);
    while (!(Uart->read (Uart->context, 0x14) & 0x10) && Drained < 4096) {
      (VOID)Uart->read (Uart->context, 0x10); Drained++;
    }
    Uart->write (Uart->context, 0x18, 0x78);
    Status = bky_uart_configure (Uart, Rom->clock_hz, 8000000);
    DEBUG ((DEBUG_WARN, "BKY RADIO v89 native runtime 8000000 drained=%u result=%d\n", Drained, Status));
    bky_bfgx_init (&Parser);
    if (!Status) BkyRadioRuntimePoll (&Io, &Parser, &Runtime, 2000);
  }
  {
    // Native boot completion is a GPIO wake IRQ followed by host DISALLOW_SLP;
    // SYS_INF_PF_INIT is unused by the vendor. Do not wait for an unsolicited
    // UART frame before sending this required host-side handshake.
    UINT8 System[6] = {0x7E, 0, 6, 0, 0x0F, 0x7E};
    unsigned Sent = 0;
    Status = bky_uart_transmit (Uart, System, sizeof (System), sizeof (System), &Sent);
    DEBUG ((DEBUG_WARN, "BKY RADIO v89 DISALLOW_SLP result=%d sent=%u\n", Status, Sent));
    if (Status || Sent != sizeof (System)) goto Done;
    BkyRadioRuntimePoll (&Io, &Parser, &Runtime, 500);
    if (!Runtime.Frames) {
      // Vendor non-TV MP13/MP15 wake method: 115200, no hardware flow,
      // transmit one zero byte, restore the observed native runtime rate.
      Status = bky_uart_configure (Uart, Rom->clock_hz, 115200);
      if (!Status) {
        Uart->write (Uart->context, 0x28, 0x00180000); // CTS/RTS flow disable
        UINT8 Zero = 0;
        Status = bky_uart_transmit (Uart, &Zero, 1, 1, &Sent);
        MicroSecondDelay (1000);
        if (!Status) Status = bky_uart_configure (Uart, Rom->clock_hz, 8000000);
      }
      DEBUG ((DEBUG_WARN, "BKY RADIO v89 UART wake result=%d sent=%u status=%08x raw=%08x\n",
        Status, Sent, Uart->read (Uart->context, 0x14), Uart->read (Uart->context, 0x20)));
      if (Status) goto Done;
      System[4] = 0x0F;
      Status = bky_uart_transmit (Uart, System, sizeof (System), sizeof (System), &Sent);
      BkyRadioRuntimePoll (&Io, &Parser, &Runtime, 500);
    }
    System[4] = 0; // source SYS_CFG_OPEN_BT
    Status = bky_uart_transmit (Uart, System, sizeof (System), sizeof (System), &Sent);
    DEBUG ((DEBUG_WARN, "BKY RADIO v89 OPEN_BT result=%d sent=%u\n", Status, Sent));
    if (Status || Sent != sizeof (System)) goto Done;
    BkyRadioRuntimePoll (&Io, &Parser, &Runtime, 5000);
    if (Runtime.BtInit) {
      CONST UINT8 Reset[3] = {0x03, 0x0C, 0};
      UINT8 Encoded[16];
      unsigned EncodedSize = 0;
      Status = bky_bt_encode (1, Reset, sizeof (Reset), Encoded, sizeof (Encoded), &EncodedSize);
      if (!Status) Status = bky_uart_transmit (Uart, Encoded, EncodedSize, EncodedSize, &Sent);
      DEBUG ((DEBUG_WARN, "BKY RADIO v89 HCI Reset write result=%d sent=%u\n", Status, Sent));
      if (!Status) BkyRadioRuntimePoll (&Io, &Parser, &Runtime, 1000);
      CONST UINT8 Queries[2][3] = {{1, 0x10, 0}, {3, 0x10, 0}};
      for (UINTN Q = 0; !Status && Q < 2; Q++) {
        Status = bky_bt_encode (1, Queries[Q], 3, Encoded, sizeof (Encoded), &EncodedSize);
        if (!Status) Status = bky_uart_transmit (Uart, Encoded, EncodedSize, EncodedSize, &Sent);
        if (!Status) BkyRadioRuntimePoll (&Io, &Parser, &Runtime, 500);
      }
    }
  }
  DEBUG ((DEBUG_WARN, "BKY RADIO v89 runtime PF_INIT=%u BT_INIT=%u calibration=%u HCI=%u\n",
    Runtime.PfInit, Runtime.BtInit, Runtime.Calibration, Runtime.Hci));
  DEBUG ((DEBUG_WARN, "BKY RADIO v89 HCI verified reset=%u version=%u features=%u\n",
    Runtime.ResetOk, Runtime.VersionOk, Runtime.FeaturesOk));
  if (!Status && Runtime.BtInit && Runtime.Calibration && Runtime.ResetOk && Runtime.VersionOk && Runtime.FeaturesOk)
    Status = BKY_RADIO_SESSION_RETAIN;
Done:
  for (UINTN I = 0; I < 3; I++) if (Files[I] != NULL) FreePool (Files[I]);
  DEBUG ((DEBUG_WARN, "BKY RADIO v89 firmware session result=%d\n", Status));
  return Status;
}
#endif
