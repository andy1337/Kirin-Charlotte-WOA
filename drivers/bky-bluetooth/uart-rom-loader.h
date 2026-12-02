/* SPDX-License-Identifier: MIT
 * Hi1105 documented UART ROM command/XMODEM transport. No board addresses,
 * file parsing, firmware execution, calibration or flash programming here.
 * Caller owns a live UART and validates the RAM destination and ROM version.
 */
#ifndef BKY_UART_ROM_LOADER_H
#define BKY_UART_ROM_LOADER_H
#include "uart-v500-pio.h"
struct bky_rom_io {
    struct bky_uart_io uart;
    void *clock_context;
    void (*delay_us)(void *, unsigned);
    /* Optional watchdog/event service after each acknowledged RAM packet. */
    void (*progress)(void *, unsigned, unsigned);
};
enum { BKY_ROM_ARGUMENT=-10, BKY_ROM_TIMEOUT=-11, BKY_ROM_PROTOCOL=-12 };
unsigned short bky_rom_crc16(const unsigned char *data,unsigned length);
int bky_rom_command(const struct bky_rom_io *io,const char *command);
int bky_rom_read(const struct bky_rom_io *io,unsigned char *out,unsigned length);
int bky_rom_wait(const struct bky_rom_io *io,unsigned char expected);
/* Preceded by FILES <chip-RAM-address> and its 'C' acknowledgement. Each
 * 1024-byte packet is zero padded, sequence/complement, CRC16 big endian.
 * Firmware download uses SOH=1 with 1024 bytes, as in Huawei's driver.
 * Completes EOT/ACK/G; bounded three retries per packet. No auto JUMP/QUIT.
 */
int bky_rom_download(const struct bky_rom_io *io,const unsigned char *data,
                     unsigned length,unsigned *acknowledged_bytes);
#endif
