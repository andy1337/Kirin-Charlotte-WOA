/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual board DT, not authorization to enable charging. */
#ifndef BKY_HI6526_PATH_BOARD_H
#define BKY_HI6526_PATH_BOARD_H
#include "hi6526-path-plan.h"
static const struct bky_main_board BkyMainBoard={
    .sense_uohm=1000U,
    .lvc_ibus_ma=5600U,
    .sc_ibus_ma=5600U,
    .sc_vbat_ovp_mv=0U,
    .lvc_drop=1U,
    .sc_drop=1U,
};
#endif
