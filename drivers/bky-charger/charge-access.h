/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_CHARGE_ACCESS_H
#define BKY_CHARGE_ACCESS_H
#include <stdint.h>
static inline uint8_t bky_charge_write_mask(uint16_t reg)
{
    switch(reg) {
    case 0xf1:return 0x10; /* normal charge, never whole-byte overwrite */
    case 0xec:return 1;case 0xed:return 7; /* V510 watchdog only */
    case 0x2b9:return 1;case 0x2d0:return 0xf8;
    case 0x2d6:return 1;case 0x2d7:return 0xf0;
    case 0x289:return 0x30;case 0x283:return 0x7f;
    case 0x282:return 0x1f;case 0x285:return 0x0f;
    case 0x284:return 0xe0;case 0x288:return 0xc7;
    case 0x2a5:return 0xc0;case 0x2a6:return 0x18;
    case 0x2a4:return 0x0c;
    default:return 0;
    }
}
static inline int bky_charge_read_allowed(uint16_t reg)
{
    return bky_charge_write_mask(reg) || reg==0x1d || reg==0x1e ||
        reg==0x1f || reg==0xfb || reg==0xfe || reg==0xf0 || reg==0xf4 ||
        reg==0xfc || reg==0xfd || reg==0x297 || reg==0x2ea ||
        reg==0x1e0 || reg==0x28a || reg==0x28b ||
        (reg>=0x1d2 && reg<=0x1d9);
}
#endif
