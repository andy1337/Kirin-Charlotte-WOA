/* SPDX-License-Identifier: GPL-2.0-only */
#include "hifi-mailbox-ring.h"

#define MAILBOX_PROTECT1 UINT32_C(0x55aa55aa)
#define MAILBOX_PROTECT2 UINT32_C(0x5a5a5a5a)
#define MAILBOX_RECORD_MAGIC UINT32_C(0xa5a5a5a5)
#define MAILBOX_RECORD_HEADER_BYTES 36u
#define MAILBOX_RECORD_MAX_BYTES 1536u
#define MAILBOX_TX_HEAD_OFFSET (2u * BKY_HIFI_MAILBOX_HEAD_BYTES)
#define MAILBOX_RX_HEAD_OFFSET (3u * BKY_HIFI_MAILBOX_HEAD_BYTES)
#define MAILBOX_DATA_OFFSET (BKY_HIFI_MAILBOX_HEAD_COUNT * BKY_HIFI_MAILBOX_HEAD_BYTES)
#define MAILBOX_TX_QUEUE_OFFSET MAILBOX_DATA_OFFSET
#define MAILBOX_RX_QUEUE_OFFSET (MAILBOX_DATA_OFFSET + BKY_HIFI_MAILBOX_QUEUE_BYTES)
#define MAILBOX_QUEUE_DATA_OFFSET 8u
#define MAILBOX_QUEUE_GUARD_BYTES 8u

static uint32_t load_le32(const volatile uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void store_le32(volatile uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static void copy_from_shared(uint8_t *dst, const volatile uint8_t *src,
    size_t bytes)
{
    while (bytes--) *dst++ = *src++;
}

static void copy_to_shared(volatile uint8_t *dst, const uint8_t *src,
    size_t bytes)
{
    while (bytes--) *dst++ = *src++;
}

static void ring_copy_from(const struct bky_hifi_mailbox_ring *ring,
    uint32_t offset, uint8_t *dst, size_t bytes)
{
    uint32_t pos = offset;
    while (bytes) {
        size_t chunk = BKY_HIFI_MAILBOX_RING_BYTES - pos;
        if (chunk > bytes) chunk = bytes;
        copy_from_shared(dst, ring->region + ring->queue_offset +
            MAILBOX_QUEUE_DATA_OFFSET + pos, chunk);
        dst += chunk;
        bytes -= chunk;
        pos = 0;
    }
}

static void ring_copy_to(const struct bky_hifi_mailbox_ring *ring,
    uint32_t offset, const uint8_t *src, size_t bytes)
{
    uint32_t pos = offset;
    while (bytes) {
        size_t chunk = BKY_HIFI_MAILBOX_RING_BYTES - pos;
        if (chunk > bytes) chunk = bytes;
        copy_to_shared(ring->region + ring->queue_offset +
            MAILBOX_QUEUE_DATA_OFFSET + pos, src, chunk);
        src += chunk;
        bytes -= chunk;
        pos = 0;
    }
}

static int queue_guard_valid(const volatile uint8_t *region, uint32_t offset)
{
    return load_le32(region + offset) == MAILBOX_PROTECT1 &&
        load_le32(region + offset + 4u) == MAILBOX_PROTECT2 &&
        load_le32(region + offset + BKY_HIFI_MAILBOX_QUEUE_BYTES - 8u) == MAILBOX_PROTECT1 &&
        load_le32(region + offset + BKY_HIFI_MAILBOX_QUEUE_BYTES - 4u) == MAILBOX_PROTECT2;
}

static int head_guard_valid(const volatile uint8_t *region, uint32_t offset)
{
    return load_le32(region + offset) == MAILBOX_PROTECT1 &&
        load_le32(region + offset + 4u) == MAILBOX_PROTECT2 &&
        load_le32(region + offset + 32u) == MAILBOX_PROTECT1 &&
        load_le32(region + offset + 36u) == MAILBOX_PROTECT2;
}

static int ring_indices(const struct bky_hifi_mailbox_ring *ring,
    uint32_t *front_bytes, uint32_t *rear_bytes)
{
    const volatile uint8_t *head = ring->region + ring->head_offset;
    uint32_t front = load_le32(head + 8u);
    uint32_t rear = load_le32(head + 12u);
    const uint32_t max_words = BKY_HIFI_MAILBOX_RING_BYTES / 4u;
    if (front >= max_words || rear >= max_words) return 0;
    *front_bytes = front * 4u;
    *rear_bytes = rear * 4u;
    return 1;
}

static uint32_t ring_used(uint32_t front, uint32_t rear)
{
    return front >= rear ? front - rear :
        BKY_HIFI_MAILBOX_RING_BYTES - (rear - front);
}

enum bky_hifi_mailbox_status bky_hifi_mailbox_ring_open(
    struct bky_hifi_mailbox_ring *ring, void *memory, size_t region_bytes,
    enum bky_hifi_mailbox_direction direction,
    bky_hifi_mailbox_barrier barrier, void *barrier_context)
{
    uint32_t front, rear, head_offset, queue_offset, mailcode;
    volatile uint8_t *region = (volatile uint8_t *)memory;
    if (!ring || !memory || !barrier || region_bytes < BKY_HIFI_MAILBOX_REGION_BYTES ||
        (direction != BKY_HIFI_MAILBOX_TX && direction != BKY_HIFI_MAILBOX_RX))
        return BKY_HIFI_MAILBOX_ARGUMENT;

    head_offset = direction == BKY_HIFI_MAILBOX_TX ?
        MAILBOX_TX_HEAD_OFFSET : MAILBOX_RX_HEAD_OFFSET;
    queue_offset = direction == BKY_HIFI_MAILBOX_TX ?
        MAILBOX_TX_QUEUE_OFFSET : MAILBOX_RX_QUEUE_OFFSET;
    mailcode = direction == BKY_HIFI_MAILBOX_TX ?
        BKY_HIFI_MAILBOX_TX_AUDIO : BKY_HIFI_MAILBOX_RX_AUDIO;

    if (!head_guard_valid(region, head_offset) ||
        !queue_guard_valid(region, queue_offset) ||
        !ring_indices(&(struct bky_hifi_mailbox_ring){
            .region = region, .head_offset = head_offset
        }, &front, &rear))
        return BKY_HIFI_MAILBOX_CORRUPT;

    ring->region = region;
    ring->head_offset = head_offset;
    ring->queue_offset = queue_offset;
    ring->expected_mailcode = mailcode;
    ring->direction = direction;
    ring->barrier = barrier;
    ring->barrier_context = barrier_context;
    return BKY_HIFI_MAILBOX_OK;
}

enum bky_hifi_mailbox_status bky_hifi_mailbox_ring_write(
    struct bky_hifi_mailbox_ring *ring, const uint8_t *record,
    size_t record_bytes, uint32_t timestamp)
{
    uint32_t front, rear, used, free_bytes;
    volatile uint8_t *head;
    if (!ring || !record || ring->direction != BKY_HIFI_MAILBOX_TX ||
        !ring->barrier || record_bytes < MAILBOX_RECORD_HEADER_BYTES ||
        record_bytes > MAILBOX_RECORD_MAX_BYTES || (record_bytes & 3u) ||
        load_le32(record) != MAILBOX_RECORD_MAGIC ||
        load_le32(record + 20u) != ring->expected_mailcode ||
        load_le32(record + 32u) > record_bytes - MAILBOX_RECORD_HEADER_BYTES ||
        ((MAILBOX_RECORD_HEADER_BYTES + load_le32(record + 32u) + 3u) & ~3u) != record_bytes)
        return BKY_HIFI_MAILBOX_ARGUMENT;
    if (!queue_guard_valid(ring->region, ring->queue_offset) ||
        !head_guard_valid(ring->region, ring->head_offset) ||
        !ring_indices(ring, &front, &rear))
        return BKY_HIFI_MAILBOX_CORRUPT;

    used = ring_used(front, rear);
    free_bytes = BKY_HIFI_MAILBOX_RING_BYTES - used - 4u;
    if (record_bytes > free_bytes) return BKY_HIFI_MAILBOX_FULL;

    ring_copy_to(ring, front, record, record_bytes);
    ring->barrier(ring->barrier_context);
    head = ring->region + ring->head_offset;
    store_le32(head + 16u, timestamp);
    store_le32(head + 8u, ((front + (uint32_t)record_bytes) %
        BKY_HIFI_MAILBOX_RING_BYTES) / 4u);
    return BKY_HIFI_MAILBOX_OK;
}

enum bky_hifi_mailbox_status bky_hifi_mailbox_ring_read(
    struct bky_hifi_mailbox_ring *ring, uint8_t *record,
    size_t capacity, size_t *record_bytes, uint32_t timestamp)
{
    uint32_t front, rear, available, payload_bytes, total_bytes;
    uint8_t header[MAILBOX_RECORD_HEADER_BYTES];
    volatile uint8_t *head;
    if (record_bytes) *record_bytes = 0;
    if (!ring || !record || !record_bytes || ring->direction != BKY_HIFI_MAILBOX_RX ||
        !ring->barrier)
        return BKY_HIFI_MAILBOX_ARGUMENT;
    if (!queue_guard_valid(ring->region, ring->queue_offset) ||
        !head_guard_valid(ring->region, ring->head_offset) ||
        !ring_indices(ring, &front, &rear))
        return BKY_HIFI_MAILBOX_CORRUPT;
    available = ring_used(front, rear);
    if (!available) return BKY_HIFI_MAILBOX_EMPTY;
    if (available < MAILBOX_RECORD_HEADER_BYTES) return BKY_HIFI_MAILBOX_CORRUPT;

    ring_copy_from(ring, rear, header, sizeof(header));
    payload_bytes = (uint32_t)header[32] | ((uint32_t)header[33] << 8) |
        ((uint32_t)header[34] << 16) | ((uint32_t)header[35] << 24);
    if (((uint32_t)header[0] | ((uint32_t)header[1] << 8) |
        ((uint32_t)header[2] << 16) | ((uint32_t)header[3] << 24)) != MAILBOX_RECORD_MAGIC ||
        (((uint32_t)header[20] | ((uint32_t)header[21] << 8) |
        ((uint32_t)header[22] << 16) | ((uint32_t)header[23] << 24)) &
        UINT32_C(0xffffff00)) != (ring->expected_mailcode & UINT32_C(0xffffff00)) ||
        payload_bytes > MAILBOX_RECORD_MAX_BYTES - MAILBOX_RECORD_HEADER_BYTES)
        return BKY_HIFI_MAILBOX_CORRUPT;
    total_bytes = (MAILBOX_RECORD_HEADER_BYTES + payload_bytes + 3u) & ~3u;
    if (total_bytes > available) return BKY_HIFI_MAILBOX_CORRUPT;
    if (total_bytes > capacity) return BKY_HIFI_MAILBOX_BUFFER_TOO_SMALL;

    ring_copy_from(ring, rear, record, total_bytes);
    ring->barrier(ring->barrier_context);
    head = ring->region + ring->head_offset;
    store_le32(head + 20u, timestamp);
    store_le32(head + 12u, ((rear + total_bytes) %
        BKY_HIFI_MAILBOX_RING_BYTES) / 4u);
    *record_bytes = total_bytes;
    return BKY_HIFI_MAILBOX_OK;
}
