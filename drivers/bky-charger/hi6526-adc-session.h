/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_ADC_SESSION_H
#define BKY_HI6526_ADC_SESSION_H
#include <stdint.h>
#include "hi6526-adc-codec.h"

/* Single conversion on an exclusively assigned V510 ADC, ordinary buck mode.
 * The adapter must serialize the bus AND ADC/SOH ownership, validate D0 and
 * implement bounded I2C calls. No user-controlled register interface. Reads
 * and writes in this unit concern ADC controls/data and mode observation
 * only: no charging, current, voltage, protection or watchdog settings.
 * delay_us is a PASSIVE wait; now_us must be monotonic. */
struct bky_hi6526_adc_io {
    void *context;
    int (*acquire)(void *context);
    void (*release)(void *context);
    int (*read)(void *context,uint16_t reg,uint8_t *value);
    int (*write)(void *context,uint16_t reg,uint8_t value);
    void (*delay_us)(void *context,unsigned us);
    uint64_t (*now_us)(void *context);
};
enum bky_hi6526_adc_result {
    BKY_ADC_OK,BKY_ADC_ARGUMENT,BKY_ADC_UNSUPPORTED_ID,BKY_ADC_BUSY,
    BKY_ADC_IO,BKY_ADC_STALE_STATUS,BKY_ADC_PULSE_INVALID,BKY_ADC_TIMEOUT,
    BKY_ADC_CLEANUP_FAILED,BKY_ADC_FAULTED
};
struct bky_hi6526_adc_session {
    uint32_t faulted;
};
struct bky_hi6526_adc_sample {
    uint32_t value;
    uint8_t channel,low,high,status;
    unsigned polls;
    uint64_t started_us,completed_us;
};
struct bky_hi6526_adc_diagnostic {
    enum bky_hi6526_adc_result primary;
    unsigned polls;
    uint8_t status,changed,cleanup_complete;
    uint8_t controls[5],sc,lvc,observed_mask;
};
/* On any failure sample is unchanged. A failed cleanup latches faulted;
 * the adapter must stop polling and resolve ownership on a real D0 cycle.
 * Starting from an active ADC/direct charge/SOH configuration is refused,
 * as is a ready bit that did not clear before this conversion's START.
 * Successful cleanup restores all five saved ADC controls and checks them.
 * Chip temperature and battery/bus current conversions remain separate. */
enum bky_hi6526_adc_result bky_hi6526_adc_single(
    struct bky_hi6526_adc_session *session,const struct bky_hi6526_adc_io *io,
    uint32_t chip_id,uint16_t revision,unsigned channel,
    struct bky_hi6526_adc_sample *sample,
    struct bky_hi6526_adc_diagnostic *diagnostic);
#endif
