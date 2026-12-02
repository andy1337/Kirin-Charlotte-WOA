/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_CHARGE_SESSION_H
#define BKY_CHARGE_SESSION_H
#include "hi6526-v510-setpoints.h"
#include "charge-access.h"
/* First board test: inherited working BUCK, ordinary USB 5V, one 180s window.
 * No protocol negotiation, direct charge, analog tuning or protection masks.
 * The adapter owns the bus for each call and supplies fresh measured ADC/NTC.
 * The battery miniport rejects NTC older than 20s; the adapter must use that
 * validated interface, not saved OCV temperature or a fallback constant. */
struct bky_charge_reading {
    uint64_t completed_us;
    uint32_t max_age_us; /* zero preserves the original 3s default; hard limit 10s */
    uint32_t vbus_mv,vusb_mv,battery_mv,gauge_mv,capacity_uah,ibat_ma;
    int32_t temperature_decic,rate_ua;
    uint8_t valid;
};
struct bky_charge_io {
    void *context;
    int (*read)(void *,uint16_t,uint8_t *);
    int (*write)(void *,uint16_t,uint8_t);
    uint64_t (*now_us)(void *);
};
enum bky_charge_reason {
    BKY_CHARGE_WAITING,BKY_CHARGE_ACTIVE,BKY_CHARGE_COMPLETE,
    BKY_CHARGE_INVALID_SAMPLE,BKY_CHARGE_TEMPERATURE,BKY_CHARGE_VOLTAGE,
    BKY_CHARGE_SOURCE,BKY_CHARGE_OWNER,BKY_CHARGE_FAULT,BKY_CHARGE_IO,
    BKY_CHARGE_VERIFY,BKY_CHARGE_DEADLINE,BKY_CHARGE_POWER_EXIT
};
struct bky_charge_session {
    uint64_t started_us,last_service_us;
    uint32_t polls,kicks,writes,verified;
    uint16_t last_reg;
    uint8_t expected,actual,power_status,cc_status,faults[8];
    uint8_t attempted,active,latched,off_verified,watchdog_owned;
    enum bky_charge_reason reason;
    struct bky_charge_reading first,last;
};
/* Fixed register/mask allowlist used by the transport and its independent tests.
 * Other register bits must be preserved by read/modify/write. No arbitrary API. */
int bky_charge_session_step(struct bky_charge_session *,const struct bky_charge_io *,
    const struct bky_charge_reading *);
int bky_charge_session_stop(struct bky_charge_session *,const struct bky_charge_io *,
    enum bky_charge_reason);
#endif
