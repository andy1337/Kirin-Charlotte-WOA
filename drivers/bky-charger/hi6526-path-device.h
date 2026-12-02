/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_PATH_DEVICE_H
#define BKY_HI6526_PATH_DEVICE_H
#include "hi6526-path-plan.h"
enum bky_path_phase {BKY_PHASE_PREPARE,BKY_PHASE_CONFIGURE,BKY_PHASE_ENABLE,BKY_PHASE_ACTIVE,BKY_PHASE_RECOVER};
enum bky_path_result {BKY_PATH_OK,BKY_PATH_ARGUMENT,BKY_PATH_STATE,BKY_PATH_BUSY,
    BKY_PATH_IO,BKY_PATH_IDENTITY,BKY_PATH_VERIFY,BKY_PATH_GUARD,BKY_PATH_UCP,
    BKY_PATH_STALE,BKY_PATH_PENDING};
struct bky_path_sample {
    uint64_t started_us,completed_us;
    uint32_t battery_mv,vusb_mv,vbus_mv,input_ma;
    uint8_t valid;
};
struct bky_main_path_io {
    void *context;
    int (*claim)(void *);
    void (*release)(void *);
    int (*read)(void *,uint16_t,uint8_t *);
    int (*write)(void *,uint16_t,uint8_t);
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *,unsigned);
    /* Real platform votes/NTC/protections/source contract/cable/auth/path
     * and independently running watchdogs; no dummy-success binding. This
     * is called outside the per-transaction I2C lock. Recover phase grants
     * safe system supply restoration, NEVER normal charging permission. */
    int (*approve)(void *,enum bky_path_phase,enum bky_main_mode);
    /* Stop auxiliary first and return success ONLY after hardware OFF
     * readback. Must attempt OFF even when approve() vetoed charging. */
    int (*stop_aux)(void *);
    /* Actual negotiated source rollback, including adapter readback. Source
     * voltage is independently remeasured AFTER this callback completes. */
    int (*source_5v)(void *);
    int (*sample)(void *,struct bky_path_sample *);
};
struct bky_main_path {
    struct bky_main_path_io io;
    struct bky_main_board board;
    uint64_t last_sample_us,last_ucp_us,reverbst_due_us;
    uint32_t writes,verified,kicks;
    uint16_t last_register;
    uint8_t owned,touched,prepared,configured,may_be_on,off_verified,aux_off_verified;
    uint8_t buck_recovered,recovery_configured,reverbst_pending,latched,ucp_started,ucp_count;
    enum bky_main_mode mode;
    enum bky_path_result last_error,stop_error;
};
/* All entry points serialize through ONE path owner; individual I2C calls
 * take/release the shared bus lock. Internal portable component, not a SYS. */
int bky_main_path_init(struct bky_main_path *,const struct bky_main_path_io *,const struct bky_main_board *);
enum bky_path_result bky_main_path_claim(struct bky_main_path *);
enum bky_path_result bky_main_path_prepare(struct bky_main_path *,enum bky_main_mode);
enum bky_path_result bky_main_path_configure(struct bky_main_path *);
enum bky_path_result bky_main_path_enable(struct bky_main_path *);
enum bky_path_result bky_main_path_service(struct bky_main_path *);
enum bky_path_result bky_main_path_stop(struct bky_main_path *);
/* Safe rollback permitted after a fault. It never resumes charging. Returns
 * PENDING until native1000ms anti-reverse protection restoration is due. Keep
 * watchdog/owner alive and call recovery_step; no busy wait or debugger stop. */
enum bky_path_result bky_main_path_recover(struct bky_main_path *);
enum bky_path_result bky_main_path_recovery_step(struct bky_main_path *);
enum bky_path_result bky_main_path_release(struct bky_main_path *);
#endif
