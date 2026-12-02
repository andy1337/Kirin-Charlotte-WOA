/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_REGISTERS_H
#define BKY_HI6526_REGISTERS_H
/* Absolute addresses, including native charlotte PAGE0_BASE=0x80.
 * Do not use the offsets printed in the vendor ADC comments as addresses.
 * tests/test_bky_adc_session.py compares these to the unmodified SOC header. */
enum {
    BKY_HI6526_ADC_CTRL0 = 0xa9,
    BKY_HI6526_ADC_START = 0xaa,
    BKY_HI6526_ADC_CTRL1 = 0xab,
    BKY_HI6526_ADC_HIGH = 0xac,
    BKY_HI6526_ADC_LOW = 0xad,
    BKY_HI6526_ADC_STATUS = 0xb2,
    BKY_HI6526_ADC_DATA = 0xb3,
    BKY_HI6526_SC_MODE = 0xfc,
    BKY_HI6526_LVC_MODE = 0xfd,
    BKY_HI6526_CHARGE_ENABLE = 0xf1,
    BKY_HI6526_CHARGE_ENABLE_MASK = 0x10
};
#endif
