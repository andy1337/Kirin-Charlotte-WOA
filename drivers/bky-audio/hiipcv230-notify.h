/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIIPCV230_NOTIFY_H
#define BKY_HIIPCV230_NOTIFY_H

#include <stdint.h>

/* This is the two-word IPC nudge for the already-written shared DDR queue,
 * not the PCM message transport. Windows mapping, clock and IRQ ownership
 * stay with the platform bus driver. */
struct bky_hiipcv230_io {
    void *context;
    uint32_t (*read32)(void *context, uint32_t offset);
    void (*write32)(void *context, uint32_t offset, uint32_t value);
    void (*barrier)(void *context);
};

enum bky_hiipcv230_status {
    BKY_HIIPCV230_OK = 0,
    BKY_HIIPCV230_ARGUMENT,
    BKY_HIIPCV230_NOT_READY,
    BKY_HIIPCV230_EMPTY,
    BKY_HIIPCV230_BUSY,
    BKY_HIIPCV230_LOCKED
};

/* The caller must have published the queue front, hold exclusive TX channel
 * serialization, and independently establish trusted DSP readiness and
 * controller ownership. No reset or clock operation occurs here. */
enum bky_hiipcv230_status bky_hiipcv230_notify_audio(
    const struct bky_hiipcv230_io *io,
    int controller_owned, int trusted_dsp_ready);

/* Copy all 12 hardware data words before acknowledging the dedicated HiFi RX
 * mailbox. Caller must connect the translated IRQ and serialize this channel;
 * dispatch/queue parsing runs after this function returns. */
enum bky_hiipcv230_status bky_hiipcv230_receive_notification(
    const struct bky_hiipcv230_io *io,
    int controller_owned, int trusted_dsp_ready,
    uint32_t words[12]);

#endif
