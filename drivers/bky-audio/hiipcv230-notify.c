/* SPDX-License-Identifier: GPL-2.0-only */
#include "hiipcv230-notify.h"

/* From live ipc_version=1 and Huawei ipc_mailbox_dev.h: TX index 32, 0x80
 * stride, BOY unlock at 0xA000; source ACPU bit0, destination HiFi bit3. */
#define TX_BASE        UINT32_C(0x1000)
#define LOCK_OFFSET    UINT32_C(0xA000)
#define UNLOCK_KEY     UINT32_C(0x1ACCE551)
#define SOURCE         (TX_BASE + UINT32_C(0x00))
#define DEST_SET       (TX_BASE + UINT32_C(0x04))
#define MODE           (TX_BASE + UINT32_C(0x10))
#define IMASK          (TX_BASE + UINT32_C(0x14))
#define SEND           (TX_BASE + UINT32_C(0x1C))
#define DATA0          (TX_BASE + UINT32_C(0x20))
#define DATA1          (TX_BASE + UINT32_C(0x24))
#define IDLE_STATUS    UINT32_C(0x10)
#define AUTO_ACK       UINT32_C(1)
#define ACPU_BIT       UINT32_C(1)
#define HIFI_BIT       UINT32_C(8)
#define RX_BASE        UINT32_C(0x100)
#define RX_MODE        (RX_BASE + UINT32_C(0x10))
#define RX_IMASK       (RX_BASE + UINT32_C(0x14))
#define RX_ICLR        (RX_BASE + UINT32_C(0x18))
#define RX_SEND        (RX_BASE + UINT32_C(0x1C))
#define RX_DATA(i)     (RX_BASE + UINT32_C(0x20) + 4u * (i))
#define DEST_STATUS    UINT32_C(0x40)

enum bky_hiipcv230_status bky_hiipcv230_notify_audio(
    const struct bky_hiipcv230_io *io,
    int controller_owned, int trusted_dsp_ready)
{
    if (!io || !io->read32 || !io->write32 || !io->barrier)
        return BKY_HIIPCV230_ARGUMENT;
    if (!controller_owned || !trusted_dsp_ready)
        return BKY_HIIPCV230_NOT_READY;

    io->write32(io->context, LOCK_OFFSET, UNLOCK_KEY);
    if (io->read32(io->context, LOCK_OFFSET) != 0)
        return BKY_HIIPCV230_LOCKED;
    if (!(io->read32(io->context, MODE) & IDLE_STATUS))
        return BKY_HIIPCV230_BUSY;

    io->write32(io->context, SOURCE, ACPU_BIT);
    if (!(io->read32(io->context, SOURCE) & ACPU_BIT))
        return BKY_HIIPCV230_BUSY;

    /* Huawei ipc_mdev_hw_send(AUTO_ACK): mask all CPU destinations, then
     * unmask HiFi, set destination/mode, write the two-word notification.
     * bsp_ipc.c sets word0=(source<<24)|(level<<8); both are zero for the
     * active extended-mailbox ACPU->HiFi audio path. Word1 is zero. */
    io->write32(io->context, IMASK, UINT32_C(0xffffffff));
    io->write32(io->context, IMASK, ~HIFI_BIT);
    io->write32(io->context, DEST_SET, HIFI_BIT);
    io->write32(io->context, MODE, AUTO_ACK);
    io->write32(io->context, DATA0, 0);
    io->write32(io->context, DATA1, 0);
    io->barrier(io->context);
    io->write32(io->context, SEND, ACPU_BIT);
    return BKY_HIIPCV230_OK;
}

enum bky_hiipcv230_status bky_hiipcv230_receive_notification(
    const struct bky_hiipcv230_io *io,
    int controller_owned, int trusted_dsp_ready,
    uint32_t words[12])
{
    uint32_t mode, unmasked;
    if (!io || !io->read32 || !io->write32 || !io->barrier || !words)
        return BKY_HIIPCV230_ARGUMENT;
    if (!controller_owned || !trusted_dsp_ready)
        return BKY_HIIPCV230_NOT_READY;
    mode = io->read32(io->context, RX_MODE);
    if (!(mode & DEST_STATUS))
        return BKY_HIIPCV230_EMPTY;
    unmasked = ACPU_BIT & ~io->read32(io->context, RX_IMASK);
    if (!unmasked)
        return BKY_HIIPCV230_BUSY;

    /* Huawei ipc_mdev_hw_read then ipc_mdev_clr_irq_and_ack: copy before
     * clearing the 12 data registers, ICLR the local CPU, and send manual
     * ACK only when the incoming mode does not request automatic ACK. */
    for (unsigned i = 0; i < 12u; ++i)
        words[i] = io->read32(io->context, RX_DATA(i));
    for (unsigned i = 0; i < 12u; ++i)
        io->write32(io->context, RX_DATA(i), 0);
    io->barrier(io->context);
    io->write32(io->context, RX_ICLR, unmasked);
    if (!(mode & AUTO_ACK))
        io->write32(io->context, RX_SEND, unmasked);
    return BKY_HIIPCV230_OK;
}
