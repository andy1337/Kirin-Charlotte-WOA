/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIFI_MAILBOX_RING_H
#define BKY_HIFI_MAILBOX_RING_H

#include <stddef.h>
#include <stdint.h>

/* Source-derived CONFIG_HIFI_IPC_3660 / CONFIG_HIFI_MEMORY_21M layout. */
#define BKY_HIFI_MAILBOX_REGION_OFFSET UINT32_C(0x00412c00)
#define BKY_HIFI_MAILBOX_REGION_BYTES  UINT32_C(0x00010000)
#define BKY_HIFI_MAILBOX_HEAD_BYTES    UINT32_C(40)
#define BKY_HIFI_MAILBOX_HEAD_COUNT   UINT32_C(30)
#define BKY_HIFI_MAILBOX_QUEUE_BYTES  UINT32_C(0x1800)
#define BKY_HIFI_MAILBOX_RING_BYTES   UINT32_C(0x17f0)
#define BKY_HIFI_MAILBOX_TX_AUDIO     UINT32_C(0x00040003)
#define BKY_HIFI_MAILBOX_RX_AUDIO     UINT32_C(0x04000003)

enum bky_hifi_mailbox_direction {
    BKY_HIFI_MAILBOX_TX = 0,
    BKY_HIFI_MAILBOX_RX = 1
};

enum bky_hifi_mailbox_status {
    BKY_HIFI_MAILBOX_OK = 0,
    BKY_HIFI_MAILBOX_EMPTY,
    BKY_HIFI_MAILBOX_FULL,
    BKY_HIFI_MAILBOX_ARGUMENT,
    BKY_HIFI_MAILBOX_CORRUPT,
    BKY_HIFI_MAILBOX_BUFFER_TOO_SMALL
};

/* The platform supplies KeMemoryBarrier (or an equivalent) so ring data is
 * visible before publishing the producer/consumer index to the other core. */
typedef void (*bky_hifi_mailbox_barrier)(void *context);

struct bky_hifi_mailbox_ring {
    volatile uint8_t *region;
    uint32_t head_offset;
    uint32_t queue_offset;
    uint32_t expected_mailcode;
    enum bky_hifi_mailbox_direction direction;
    bky_hifi_mailbox_barrier barrier;
    void *barrier_context;
};

/* Opens an already initialized vendor mailbox. It validates all guard words
 * and indices and never initializes, resets, or clears shared DSP memory. */
enum bky_hifi_mailbox_status bky_hifi_mailbox_ring_open(
    struct bky_hifi_mailbox_ring *ring, void *region, size_t region_bytes,
    enum bky_hifi_mailbox_direction direction,
    bky_hifi_mailbox_barrier barrier, void *barrier_context);

/* TX accepts one already encoded vendor mail record (header+payload). Call
 * the platform IPC notification only after this returns OK. */
enum bky_hifi_mailbox_status bky_hifi_mailbox_ring_write(
    struct bky_hifi_mailbox_ring *ring, const uint8_t *record,
    size_t record_bytes, uint32_t timestamp);

/* RX returns one complete vendor record from the shared HIFI->ACPU channel,
 * including non-audio messages. Caller must dispatch by record mailcode.
 * The read index advances only after successful validation and copy. */
enum bky_hifi_mailbox_status bky_hifi_mailbox_ring_read(
    struct bky_hifi_mailbox_ring *ring, uint8_t *record,
    size_t capacity, size_t *record_bytes, uint32_t timestamp);

#endif
