/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_V510_SETPOINTS_H
#define BKY_HI6526_V510_SETPOINTS_H
#include <stdint.h>
/* Pure encoders for the physical board's V510. No bus access, charge enable,
 * source negotiation or watchdog changes. Caller applies board/temperature/
 * negotiated ceilings before encoding, while charging is stopped. */
struct bky_hi6526_field {uint16_t reg;uint8_t mask,shift,value;};
struct bky_hi6526_input_context {
    unsigned vbus_mv;
    uint8_t input_limit,factory,calibration;
};
int bky_hi6526_v510_input(unsigned requested_ma,
    const struct bky_hi6526_input_context *context,struct bky_hi6526_field *out);
/* current_bias_ma is the native feedback stage's 0..400mA correction.
 * GAP conversion depends on actual pack voltage; do not invert it using the
 * native get_charge_current callback's legacy 100mA diagnostic conversion. */
int bky_hi6526_v510_charge(unsigned requested_ma,unsigned battery_mv,
    unsigned current_bias_ma,int wireless_12v,struct bky_hi6526_field *out);
int bky_hi6526_v510_voltage(unsigned requested_mv,struct bky_hi6526_field *out);
/* Vendor silicon workaround forces termination code3 (400mA), even when
 * charging_core requests the board's 320mA. Preserve that distinction. */
int bky_hi6526_v510_termination(unsigned requested_ma,struct bky_hi6526_field *out);
/* Active watchdog durations only. Returns timer field; actual control must
 * refresh the watchdog first and guarantee periodic service after enabling. */
int bky_hi6526_v510_watchdog(unsigned seconds,struct bky_hi6526_field *out);
#endif
