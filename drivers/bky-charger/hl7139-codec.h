/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HL7139_CODEC_H
#define BKY_HL7139_CODEC_H
#include <stddef.h>
#include <stdint.h>
enum bky_hl7139_mode {BKY_HL7139_SC,BKY_HL7139_LVC};
struct bky_hl7139_board {
    uint32_t frequency_khz,watchdog_ms,sense_actual,sense_config;
    uint32_t sc_input_ocp_ma,sc_battery_ocp_ma,battery_ovp_mv;
    uint8_t slave,poll_irq,role;
};
struct bky_hl7139_field {uint8_t reg,mask,shift,value;};
enum bky_hl7139_setting {BKY_HL_VBAT_OVP,BKY_HL_IBAT_OCP,BKY_HL_VBUS_OVP,
    BKY_HL_VGS,BKY_HL_IIN_OCP,BKY_HL_TRACK_OV,BKY_HL_TRACK_UV,BKY_HL_FREQUENCY,BKY_HL_WATCHDOG};
/* Pure native encoders. Return1 with 1..2 fields,0 on bad arguments, preserving
 * outputs. Values are native chip requests; ADC sense correction is separate.
 * No software current ceiling is granted by a hardware OCP threshold. */
int bky_hl7139_encode(enum bky_hl7139_setting,uint32_t requested,
    enum bky_hl7139_mode,struct bky_hl7139_field out[2],size_t *count);
int bky_hl7139_identity(uint8_t raw,uint8_t *revision);
struct bky_hl7139_adc {uint32_t vbus_mv,input_ma,battery_mv,battery_ma,die_c;};
/* Atomic register-read buffer0x42..0x4e. No battery NTC substitution and no
 * claim of conversion freshness/coherence beyond what hardware guarantees. */
int bky_hl7139_adc_decode(const uint8_t *bytes,size_t,uint8_t mode_register,
    uint32_t sense_config,uint32_t sense_actual,struct bky_hl7139_adc *);
/* Read-to-clear event bytes must come from one owner; this routine only
 * classifies them and never performs reads or discards unknown event bits. */
uint32_t bky_hl7139_faults(uint8_t interrupt,uint8_t status_a,uint8_t status_b);
#endif
