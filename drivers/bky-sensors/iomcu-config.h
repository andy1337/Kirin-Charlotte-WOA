/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_IOMCU_CONFIG_H
#define BKY_IOMCU_CONFIG_H
#include <stddef.h>
#include <stdint.h>
/* Build the native 4KiB board configuration in ordinary caller-owned RAM.
 * No live MMIO/shared-memory access. Before actual MCU boot the platform must
 * validate loaded image, power, logs/dump reservations and calibration. */
int bky_iomcu_config_build(uint8_t *out,size_t bytes,uint64_t system_counter,
    uint64_t boot_time_ns);
/* Validate an immutable config copy and resolve one of the 16 native nodes. */
int bky_iomcu_config_node(const uint8_t *copy,size_t bytes,unsigned id,
    size_t expected_bytes,size_t *offset);
/* Update only a node in the caller's RAM copy; all layout is verified first. */
int bky_iomcu_config_put(uint8_t *copy,size_t bytes,unsigned id,
    const void *data,size_t data_bytes);
#endif
