/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HI6526_PATH_PLAN_H
#define BKY_HI6526_PATH_PLAN_H
#include <stddef.h>
#include <stdint.h>
#include "hi6526-v510-setpoints.h"
#include "hi6526-i2c-plan.h"
enum bky_main_mode {BKY_MAIN_NONE,BKY_MAIN_LVC,BKY_MAIN_SC};
enum bky_path_recipe {BKY_PATH_PREPARE,BKY_PATH_CONFIGURE,BKY_PATH_ENABLE,
    BKY_PATH_AFTER_ENABLE,BKY_PATH_STOP,BKY_PATH_RECOVER_BUCK};
enum bky_path_step_kind {BKY_PATH_FIELD,BKY_PATH_DELAY,BKY_PATH_KICK};
struct bky_path_step {
    struct bky_hi6526_field field;
    uint32_t delay_us;
    enum bky_path_step_kind kind;
};
#define BKY_PATH_MAX_STEPS 72
struct bky_path_plan {struct bky_path_step step[BKY_PATH_MAX_STEPS];uint8_t count;};
struct bky_main_board {
    uint32_t sense_uohm,lvc_ibus_ma,sc_ibus_ma,sc_vbat_ovp_mv;
    uint8_t lvc_drop,sc_drop;
};
/* Warm initialized V510 ONLY; no global common/UFCS/OTG-source/reset/efuse
 * tables. Caller owns the system power path and real watchdog supervision.
 * Recipes alone do not grant adapter/cable/authentication/NTC permission. */
int bky_main_path_plan(enum bky_path_recipe,enum bky_main_mode,
    const struct bky_main_board *,uint32_t battery_mv,struct bky_path_plan *);
/* Fixed native sink field set; not a userspace register interface. Event
 * and protocol ownership stay separate. Full-byte writes require native RMW. */
uint8_t bky_main_path_write_mask(uint16_t reg);
int bky_main_path_read_allowed(uint16_t reg);
int bky_hi6526_i2c_path_plan(uint16_t reg,int write,uint8_t value,struct bky_hi6526_i2c_plan *);
#endif
