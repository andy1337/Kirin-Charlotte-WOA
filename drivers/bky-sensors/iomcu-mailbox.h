/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_IOMCU_MAILBOX_H
#define BKY_IOMCU_MAILBOX_H
#include <stddef.h>
#include <stdint.h>
/* Fixed board AO IPC APPLE: TX channel0 AP1->MCU0, RX channel1 MCU0->AP1.
 * Platform supplies exclusive channel ownership, mapped resources, IRQ495,
 * ordered MMIO, an actual memory barrier and a bounded microsecond delay.
 * No MCU boot/config/image validation, SHMEM access or implicit retries here. */
struct bky_mailbox_io {
    void *context;
    uint32_t (*read)(void *context,uint32_t offset);
    void (*write)(void *context,uint32_t offset,uint32_t value);
    void (*barrier)(void *context);
    void (*delay_us)(void *context,unsigned us);
};
enum bky_mailbox_result {BKY_MAILBOX_OK,BKY_MAILBOX_ARGUMENT,BKY_MAILBOX_UNAVAILABLE,
    BKY_MAILBOX_BUSY,BKY_MAILBOX_LOCKED,BKY_MAILBOX_NOT_OURS,BKY_MAILBOX_OWNER_LOST};
enum bky_mailbox_result bky_iomcu_mailbox_send(const struct bky_mailbox_io *io,
    const uint32_t *words,size_t count,int automatic_ack);
/* Copy all eight words before ACK. Caller preallocates storage; payload SHMEM
 * must be copied separately under its protocol before releasing that memory. */
enum bky_mailbox_result bky_iomcu_mailbox_receive(const struct bky_mailbox_io *io,
    uint32_t words[8]);
/* Complete only our TX ACK; refuses idle/foreign/source states. */
enum bky_mailbox_result bky_iomcu_mailbox_complete(const struct bky_mailbox_io *io);
#endif
