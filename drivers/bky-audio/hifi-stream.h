/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIFI_STREAM_H
#define BKY_HIFI_STREAM_H
#include <stddef.h>
#include <stdint.h>
#include "hifi-pcm.h"

enum bky_hifi_stream_state {
    BKY_HIFI_STREAM_EMPTY=0,
    BKY_HIFI_STREAM_OPEN,
    BKY_HIFI_STREAM_RUNNING,
    BKY_HIFI_STREAM_STOPPING,
    BKY_HIFI_STREAM_FAULT,
    BKY_HIFI_STREAM_CLOSED
};
enum bky_hifi_stream_status {
    BKY_HIFI_STREAM_OK=0,
    BKY_HIFI_STREAM_ARGUMENT,
    BKY_HIFI_STREAM_UNSUPPORTED,
    BKY_HIFI_STREAM_BAD_STATE,
    BKY_HIFI_STREAM_TRANSPORT_ERROR,
    BKY_HIFI_STREAM_BAD_MESSAGE,
    BKY_HIFI_STREAM_NOT_FOR_STREAM,
    BKY_HIFI_STREAM_DROPPED_PERIOD,
    BKY_HIFI_STREAM_CALLBACK_ERROR
};
enum bky_hifi_period_phase {
    BKY_HIFI_PERIOD_SUBMIT=0,
    BKY_HIFI_PERIOD_COMPLETE=1
};
struct bky_hifi_stream_config {
    uint16_t device;
    uint16_t mode; /* Native PCM mode: 0 playback, 1 capture. */
    uint32_t channels,rate,period_frames,period_count,format;
    uint64_t wire_base;     /* Native offsets are relative to playback buffer0. */
    uint64_t assigned_base; /* Per-direction reserved region from board DT. */
    uint32_t assigned_bytes;
    uint32_t period_bytes;
};
struct bky_hifi_stream_ops {
    void *context;
    /* Return zero on success. Mailbox ownership/transport is platform-owned. */
    int (*send)(void *context,const uint8_t *message,size_t bytes);
    /* Render copies into DSP memory on SUBMIT; capture copies out on COMPLETE. */
    int (*period)(void *context,enum bky_hifi_period_phase phase,
        unsigned slot,uint32_t region_offset,uint32_t bytes,int discard);
};
struct bky_hifi_stream {
    struct bky_hifi_stream_config config;
    enum bky_hifi_stream_state state;
    uint32_t active_slot,completed_periods,submitted_periods;
    enum bky_hifi_stream_status fault;
};

void bky_hifi_stream_init(struct bky_hifi_stream *stream);
enum bky_hifi_stream_status bky_hifi_stream_open(struct bky_hifi_stream *stream,
    const struct bky_hifi_stream_ops *ops,const struct bky_hifi_stream_config *config);
enum bky_hifi_stream_status bky_hifi_stream_start(struct bky_hifi_stream *stream,
    const struct bky_hifi_stream_ops *ops);
enum bky_hifi_stream_status bky_hifi_stream_period(struct bky_hifi_stream *stream,
    const struct bky_hifi_stream_ops *ops,const uint8_t *message,size_t bytes);
enum bky_hifi_stream_status bky_hifi_stream_stop(struct bky_hifi_stream *stream,
    const struct bky_hifi_stream_ops *ops);
enum bky_hifi_stream_status bky_hifi_stream_stop_complete(struct bky_hifi_stream *stream,
    const uint8_t *message,size_t bytes);
enum bky_hifi_stream_status bky_hifi_stream_close(struct bky_hifi_stream *stream,
    const struct bky_hifi_stream_ops *ops);
/* Only call after platform code has independently confirmed DSP quiescence. */
enum bky_hifi_stream_status bky_hifi_stream_dsp_quiesced(struct bky_hifi_stream *stream);
#endif
