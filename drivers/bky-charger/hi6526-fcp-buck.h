/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_FCP_BUCK_H
#define BKY_HI6526_FCP_BUCK_H
#include "hi6526-accp.h"
#include "adapter-fcp-scp.h"
#include "hi6526-fcp-charge-plan.h"
enum bky_fcp_phase {BKY_FCP_PREFLIGHT,BKY_FCP_DETECT,BKY_FCP_TRANSITION,BKY_FCP_READY,BKY_FCP_RECOVER,
    BKY_FCP_CHARGING};
enum bky_fcp_result {BKY_FCP_OK,BKY_FCP_ARGUMENT,BKY_FCP_STATE,BKY_FCP_OWNER,
    BKY_FCP_IO,BKY_FCP_IDENTITY,BKY_FCP_GUARD,BKY_FCP_VERIFY,BKY_FCP_STALE,
    BKY_FCP_TIMEOUT,BKY_FCP_PROTOCOL,BKY_FCP_CAPABILITY};
struct bky_fcp_sample {
    uint64_t started_us,completed_us;
    uint32_t vbus_mv,vusb_mv;
    uint8_t valid,detached; /* detached requires an actual TCPC/source observation */
};
struct bky_fcp_buck_io {
    void *context;
    /* ONE real power-path and USB/protocol lease, held through measured
     * rollback and engine teardown. Quiesce KD/DWC3/xHCI before granting it.
     * A cable unplug or a constant-success callback is not ownership. */
    int (*claim)(void *);
    void (*release)(void *);
    /* Protocol operation lock, NOT the I2C bus lock: service callbacks may
     * sample/maintain the chip. Each paged I2C transaction locks separately. */
    int (*engine_enter)(void *);
    void (*engine_leave)(void *);
    int (*read)(void *,uint16_t,uint8_t *);
    int (*write)(void *,uint16_t,uint8_t);
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *,unsigned); /* PASSIVE sleep, <=1000us per call */
    /* Actual dedicated-source/cable/CC/NTC/fault/vote/protocol ownership
     * and independent watchdog service. Preserve the native antifake-fail
     * veto; this module supplies no replacement authentication result.
     * Recovery grants safe supply restoration, not charging permission. */
    int (*approve)(void *,enum bky_fcp_phase);
    int (*stop_aux)(void *); /* actual OFF readback, even after charge veto */
    int (*sample)(void *,struct bky_fcp_sample *); /* new real ADC conversion */
};
struct bky_fcp_buck {
    struct bky_fcp_buck_io io;
    struct bky_accp engine;
    struct bky_fcp_caps capabilities;
    struct bky_fcp_sample last_sample;
    uint64_t last_alive_us,last_kick_us,last_service_us,transition_completed_us;
    uint32_t writes,verified,kicks;
    uint16_t last_register;
    uint8_t owned,touched,watchdog_owned,off_verified,aux_off_verified;
    uint8_t voltage_may_have_changed,ready9,recovered5,reset_pending,latched;
    enum bky_fcp_phase phase;
    enum bky_fcp_result error,stop_error,callback_error;
    enum bky_adapter_result adapter_error;
    struct bky_fcp_charge_plan charge_plan;
    uint64_t charge_policy_us;
    uint8_t charge_active,charge_may_be_on;
};
struct bky_fcp_charge_source {
    void *context;
    /* Read fresh real battery/source/thermal/SOH/NTC/fault and policy votes.
     * All pointed-to data remains valid until this callback is called again.
     * normal_path_idle means no competing power-path writer, excluding this
     * controller's own normal-charge enable. Caps/now/readiness are replaced
     * with the controller's measured/owned state, never trusted from here. */
    int (*reading)(void *,struct bky_fcp_charge_plan_request *);
};
/* Warm, initialized V510 BUCK only. Start negotiates 9V with charge OFF;
 * charge() applies bounded fresh setpoints and enables CHG_EN last. It must
 * run at least every 3s while charging; service alone cannot renew policy.
 * This is still a portable controller, not a SYS/full multi-IC supervisor.
 * The real driver serializes ALL calls, including worker and power exit. */
int bky_fcp_buck_init(struct bky_fcp_buck *,const struct bky_fcp_buck_io *);
enum bky_fcp_result bky_fcp_buck_start(struct bky_fcp_buck *);
enum bky_fcp_result bky_fcp_buck_service(struct bky_fcp_buck *);
enum bky_fcp_result bky_fcp_buck_charge(struct bky_fcp_buck *,const struct bky_fcp_charge_source *);
enum bky_fcp_result bky_fcp_buck_stop(struct bky_fcp_buck *);
enum bky_fcp_result bky_fcp_buck_recover(struct bky_fcp_buck *);
enum bky_fcp_result bky_fcp_buck_release(struct bky_fcp_buck *);
/* Native strict +/-500mV window (boundaries excluded), only board5V/9V. */
int bky_fcp_voltage_in_window(unsigned requested_mv,unsigned measured_mv);
#endif
