/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_IOMCU_V5_H
#define BKY_IOMCU_V5_H
#include <stddef.h>
#include <stdint.h>
/* Board CONFIG_INPUTHUB_30 + CONFIG_INPUTHUB_20 + CONFIG_IPC_V5.
 * Views refer to caller-owned immutable copies, never directly to live DMA.
 * MCU/shared-memory ownership and acknowledgement belong to the bus driver. */
struct bky_iomcu_message {
    const uint8_t *tcp;
    size_t tcp_bytes;
    uint32_t shared_offset;
    uint8_t priority, response, version, transaction, shared;
};
struct bky_sensor_batch {
    const uint8_t *elements;
    uint64_t timestamp_ns;
    uint16_t flags, count, element_bytes, interval_ms;
    uint8_t tag, transaction;
};
enum bky_iomcu_result {
    BKY_IOMCU_OK, BKY_IOMCU_ARGUMENT, BKY_IOMCU_LENGTH,
    BKY_IOMCU_PROTOCOL, BKY_IOMCU_OWNERSHIP, BKY_IOMCU_TIMESTAMP
};
enum bky_iomcu_result bky_iomcu_v5_message(const uint8_t *mailbox,size_t bytes,
    const uint8_t *shared_copy,size_t shared_bytes,struct bky_iomcu_message *out);
enum bky_iomcu_result bky_iomcu_amsm_sensor_batch(
    const struct bky_iomcu_message *message,struct bky_sensor_batch *out);
/* Timestamp is native monotonic nanoseconds, not Windows FILETIME. With no
 * native valid-timestamp flag, the bus supplies its receive timestamp. */
enum bky_iomcu_result bky_iomcu_sample_time(const struct bky_sensor_batch *batch,
    uint16_t index,uint64_t received_ns,uint64_t *timestamp_ns);
#endif
