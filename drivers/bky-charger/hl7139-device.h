/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HL7139_DEVICE_H
#define BKY_HL7139_DEVICE_H
#include "hl7139-config.h"
enum bky_hl7139_result {
    BKY_HL_OK,BKY_HL_ARGUMENT,BKY_HL_BUSY,BKY_HL_IO,BKY_HL_IDENTITY,
    BKY_HL_STATE,BKY_HL_VERIFY,BKY_HL_GUARD,BKY_HL_FAULT
};
struct bky_hl7139_io {
    void *context;
    /* Device lease across the session; individual bounded I2C operations
     * additionally serialize the shared controller. Never hold the bus
     * across callbacks, sleeps or the whole charging session. */
    int (*claim)(void *);
    void (*release)(void *);
    int (*read)(void *,uint8_t,uint8_t *,size_t);
    int (*write)(void *,uint8_t,uint8_t);
    /* Actual main/aux path, source contract/authentication/cable limits,
     * fresh battery NTC, software limits, detach and independently running
     * watchdog service must ALL be validated by the platform supervisor.
     * Rev0 has the native watchdog-disable erratum. Rev2's actual feeding
     * mechanism has NOT been established: do not bind a dummy callback.
     * This callback does not itself grant a voltage/current contract. */
    int (*supervise)(void *,enum bky_hl7139_mode,uint32_t watchdog_ms,int active);
    /* Prepare/remove the actual IRQ or bounded polling owner. Must quiesce
     * the worker before returning from disarm. No event reads elsewhere. */
    int (*events)(void *,int arm,int poll);
    /* Receives all three raw bytes, including track/UCP/state changes.
     * Return0 to stop; known fatal faults cannot be accepted by this hook. */
    int (*event_policy)(void *,const uint8_t raw[3]);
};
struct bky_hl7139_device {
    struct bky_hl7139_io io;
    struct bky_hl7139_board board;
    struct bky_hl7139_config config;
    uint32_t writes,event_reads,faults;
    uint8_t revision,owned,configured,armed,may_be_on,off_verified,latched;
    uint8_t event_last[3],event_latched[3],event_valid;
    enum bky_hl7139_result last_error,stop_error;
};
/* Portable internal component, NOT an installed Windows driver. The owner
 * serializes ALL calls, including the event worker and power exit path. */
int bky_hl7139_device_init(struct bky_hl7139_device *,const struct bky_hl7139_io *,
    const struct bky_hl7139_board *);
enum bky_hl7139_result bky_hl7139_claim(struct bky_hl7139_device *);
enum bky_hl7139_result bky_hl7139_configure(struct bky_hl7139_device *,enum bky_hl7139_mode);
enum bky_hl7139_result bky_hl7139_enable(struct bky_hl7139_device *);
enum bky_hl7139_result bky_hl7139_service(struct bky_hl7139_device *);
enum bky_hl7139_result bky_hl7139_snapshot(struct bky_hl7139_device *,struct bky_hl7139_adc *);
/* OFF never replays a native LVC enable recipe, never resets the chip, and
 * never requires a healthy source/NTC callback. Unknown OFF retains lease. */
enum bky_hl7139_result bky_hl7139_stop(struct bky_hl7139_device *);
enum bky_hl7139_result bky_hl7139_release(struct bky_hl7139_device *);
#endif
