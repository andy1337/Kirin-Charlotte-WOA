// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef BKY_RADIO_BOARD_H
#define BKY_RADIO_BOARD_H
#include <Library/BkySpmiLib.h>
#include "hi1105-board.h"
#include "uart-rom-loader.h"
#include "BkyRadioFirmware.h"

// v83 RAM restoration test is frozen in connectivity-v83/firmware-source.

STATIC BKY_SPMI mRadioSpmi;
STATIC VOID BkyRadioSpmiDelay (UINTN Microseconds)
{
  MicroSecondDelay (Microseconds);
}
STATIC unsigned int BkyRadioBoardRead (VOID *Context, unsigned int Address)
{
  (VOID)Context;
  return MmioRead32 (Address);
}
STATIC VOID BkyRadioBoardWrite (VOID *Context, unsigned int Address, unsigned int Value)
{
  (VOID)Context;
  ASSERT ((Address >= 0xFF800000 && Address < 0xFF802000) ||
          Address == 0xFF806004 || Address == 0xFF80601C ||
          Address == 0xFF806030 || Address == 0xFF806044 ||
          (Address >= 0xFF881000 && Address <= 0xFF881028) ||
          Address == 0xFFB850AC || Address == 0xFFB850F4);
  MmioWrite32 (Address, Value);
}
STATIC int BkyRadioPmuRead (VOID *Context, unsigned char *Value)
{
  EFI_TPL OldTpl;
  EFI_STATUS Status;
  (VOID)Context;
  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);
  Status = BkySpmiRead8 (&mRadioSpmi, 9, 0x4A, Value);
  gBS->RestoreTPL (OldTpl);
  return EFI_ERROR (Status) ? -1 : 0;
}
STATIC int BkyRadioPmuWrite (VOID *Context, unsigned char Value)
{
  EFI_TPL OldTpl;
  EFI_STATUS Status;
  (VOID)Context;
  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);
  Status = BkySpmiWrite8 (&mRadioSpmi, 9, 0x4A, Value);
  gBS->RestoreTPL (OldTpl);
  return EFI_ERROR (Status) ? -1 : 0;
}
STATIC VOID BkyRadioBoardProbe (VOID)
{
  struct bky_radio_board_io Io = {
    NULL, BkyRadioBoardRead, BkyRadioBoardWrite, BkyRadioPmuRead,
    BkyRadioPmuWrite, BkyRadioApbDelay, BkyRadioFirmwareTest
  };
  struct bky_radio_rom_result Result;
  INTN Status;
  DEBUG ((DEBUG_WARN, "BKY RADIO v82 board begin: gpio1=%08x uart_cfg=%08x uart_stat=%08x uart_baud=%08x parent=%08x\n",
    MmioRead32 (0xFF8060DC), MmioRead32 (0xFF881028), MmioRead32 (0xFF881014),
    MmioRead32 (0xFF881000), MmioRead32 (0xFFB850F8)));
  BkySpmiInitialize (&mRadioSpmi, BkyRadioSpmiDelay);
  mRadioSpmi.Quiet = TRUE;
  Status = bky_radio_rom_probe (&Io, &Result);
  DEBUG ((DEBUG_WARN, "BKY RADIO v82 ROM result=%d stage=%u restored=%u hz=%u divisor=%08x config=%08x status=%08x uart_result=%d sent=%u idle=%u rx=%u\n",
    Status, Result.stage, Result.restored, Result.clock_hz, Result.baud_register,
    Result.uart_config, Result.uart_status, Result.uart_result, Result.sent,
    Result.tx_idle, Result.received));
  DEBUG ((DEBUG_WARN, "BKY RADIO v82 state gpio=%08x/%08x/%08x mux=%08x/%08x pmu=%02x/%02x uart=%08x\n",
    Result.gpio_before, Result.gpio_powered, Result.gpio_after,
    Result.mux_before, Result.mux_after, Result.pmu_before, Result.pmu_after,
    Result.uart_config_after));
  mBkyBluetoothReady = !Status && Result.retained;
  DEBUG ((DEBUG_WARN, "BKY RADIO v89 ROM session result=%d retained=%u Windows-BTHX-ready=%u\n",
    Result.session_result, Result.retained, mBkyBluetoothReady));
  for (UINTN Index = 0; Index < Result.received; Index += 16) {
    DEBUG ((DEBUG_WARN, "BKY RADIO v82 ROM bytes %u:", (UINT32)Index));
    for (UINTN Byte = Index; Byte < Result.received && Byte < Index + 16; Byte++) {
      DEBUG ((DEBUG_WARN, " %02x", Result.response[Byte]));
    }
    DEBUG ((DEBUG_WARN, "\n"));
  }
}
#ifndef BKY_ENABLE_BCPU_WIFI_OPEN
#define BKY_ENABLE_BCPU_WIFI_OPEN 0
#endif
#if BKY_ENABLE_BCPU_WIFI_OPEN
STATIC VOID BkyRadioWifiNotifyOpen (VOID)
{
  // Native wlan_power_on() informs the already running BCPU after the
  // WCPU boot succeeds, before wlan_pm_custom_cali(). This is a normal
  // coexistence notification, not SYS_CFG_OPEN_WIFI (a power command).
  struct bky_radio_board_io Board = {
    NULL, BkyRadioBoardRead, BkyRadioBoardWrite, BkyRadioPmuRead,
    BkyRadioPmuWrite, BkyRadioApbDelay, BkyRadioFirmwareTest
  };
  struct bky_uart_io Uart = {&Board, bky_radio_uart_read, bky_radio_uart_write};
  CONST UINT8 Message[6] = {0x7E, 0, 6, 0, 0x25, 0x7E};
  unsigned Sent = 0;
  INTN Status;
  if (!mBkyBluetoothReady || !mBkyWifiReady) return;
  Status = bky_uart_transmit (&Uart, Message, sizeof (Message), sizeof (Message), &Sent);
  DEBUG ((DEBUG_WARN, "BKY RADIO native NOTIFY_WIFI_OPEN result=%d sent=%u status=%08x raw=%08x\n",
    (INT32)Status, Sent, Uart.read (Uart.context, 0x14), Uart.read (Uart.context, 0x20)));
}
#endif
#endif
