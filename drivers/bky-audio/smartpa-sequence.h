/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_SMARTPA_SEQUENCE_H
#define BKY_SMARTPA_SEQUENCE_H
#include <stddef.h>
#include <stdint.h>
/* Actual TFA9874 HAL nodes, not a generic amplifier register programming API.
 * Caller must hold the bus/route lock, verify the physical chip/revision,
 * establish native reset/power/DSP route and protection, and execute at PASSIVE.
 * Bus callbacks handle the board's 8-bit register/16-bit big-endian regmap.
 * No reset, firmware load, GPIO operation, retry or automatic unmute here. */
struct bky_smartpa_node {uint32_t reg,mask,value,delay_ms,type;};
struct bky_smartpa_scene {
    const char *name;
    /* Original per-chip XML mask (all 0x01), not a global routing mask. */
    uint32_t control_mask;
    const struct bky_smartpa_node *nodes;
    size_t count;
};
struct bky_smartpa_board {
    uint32_t controller;
    uint8_t address,logical_id;
    uint16_t revision;
    const struct bky_smartpa_scene *scenes;
    size_t scene_count;
};
struct bky_smartpa_io {
    void *context;
    /* Return nonzero on success, zero on bus error. */
    int (*read)(void *context,uint8_t reg,uint16_t *value);
    int (*write)(void *context,uint8_t reg,uint16_t value);
    /* sleep=1 for explicit DELAY and final write delay, native mdelay otherwise.
     * Platform adapter may sleep for both when it preserves this bus lock. */
    void (*delay)(void *context,unsigned milliseconds,int sleep);
};
enum bky_smartpa_result {BKY_SMARTPA_OK,BKY_SMARTPA_ARGUMENT,BKY_SMARTPA_IO_ERROR};
/* The entire immutable scene is validated before any bus access. An I/O error
 * stops execution at failed_index; recovery/mute belongs to the route owner.
 * Native bulk writer continues after errors; we deliberately do not unmute
 * after an incomplete initialization. Per-node successful semantics match it. */
int bky_smartpa_scene_valid(const struct bky_smartpa_scene *scene);
enum bky_smartpa_result bky_smartpa_execute(const struct bky_smartpa_io *io,
    const struct bky_smartpa_scene *scene,size_t *failed_index);
/* Returns only the original board table after an exact controller/address/
 * logical-id/revision match. No address scan or fallback to another PA model. */
const struct bky_smartpa_board *bky_smartpa_board_match(uint32_t controller,
    unsigned address,unsigned logical_id,unsigned revision);
extern const struct bky_smartpa_board bky_smartpa_boards[6];
#endif
