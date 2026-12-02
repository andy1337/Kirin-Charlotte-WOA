/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_ADC_CODEC_H
#define BKY_HI6526_ADC_CODEC_H
#include <stdint.h>

/* Source: hisi_scharger_v600_base.c and the physical V510 register map.
 * Pure conversion/selection only: no ADC start, charger settings, bus access,
 * measurement freshness, source negotiation or battery temperature claim. */
enum bky_hi6526_adc_channel {
    BKY_ADC_VUSB=0, BKY_ADC_IBUS=1, BKY_ADC_VBUS=2, BKY_ADC_VOUT=3,
    BKY_ADC_VBAT=4, BKY_ADC_IBAT=5, BKY_ADC_VACR=6,
    BKY_ADC_IBUS_REF=8, BKY_ADC_DPDM=10, BKY_ADC_TSBAT=11,
    BKY_ADC_TSBUS=12, BKY_ADC_TSCHIP=13
};
int bky_hi6526_adc_select(unsigned channel,uint8_t *low,uint8_t *high);
/* Native validity flag rejects the pulse_non_chg condition even when bit4
 * is set. This alone cannot establish that a particular conversion is new. */
int bky_hi6526_adc_ready(uint8_t status);
int bky_hi6526_adc_decode(unsigned channel,uint8_t low,uint8_t high,
    int lvc_mode,uint32_t *value);
int bky_hi6526_v510_chip_temperature(uint32_t raw,int32_t *celsius);
int bky_hi6526_v510_ibat_ma(uint32_t raw,unsigned sense_uohm,uint32_t *ma);
/* Native input-current correction depends on actual direct-charge mode and
 * the read-back ILIMIT code, not the requested current or V510 setting code.
 * Absent USB and silicon's 5333 sentinel produce the native zero result. */
int bky_hi6526_v510_ibus_ma(uint32_t raw,int direct_mode,unsigned ilimit_code,
    int source_present,uint32_t *ma);
#endif
