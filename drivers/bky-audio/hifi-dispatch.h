/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIFI_DISPATCH_H
#define BKY_HIFI_DISPATCH_H
#include "hifi-mailbox-ring.h"
#include "hifi-stream.h"

#define BKY_HIFI_DISPATCH_RECORD_BYTES 1536u
#define BKY_HIFI_DISPATCH_STREAMS 2u

enum bky_hifi_dispatch_status {
    BKY_HIFI_DISPATCH_OK=0,
    BKY_HIFI_DISPATCH_ARGUMENT,
    BKY_HIFI_DISPATCH_REENTRANT,
    BKY_HIFI_DISPATCH_RING_ERROR,
    BKY_HIFI_DISPATCH_BAD_RECORD,
    BKY_HIFI_DISPATCH_STREAM_ERROR,
    BKY_HIFI_DISPATCH_OTHER_ERROR
};
struct bky_hifi_dispatch_binding {
    uint16_t device,mode;
    struct bky_hifi_stream *stream;
    struct bky_hifi_stream_ops ops;
};
/* Non-PCM consumers receive a borrowed, complete, already consumed record.
 * No callback may retain scratch pointers or recursively consume this ring. */
typedef int (*bky_hifi_dispatch_other)(void *context,const uint8_t *record,
    size_t bytes,uint32_t mailcode);
struct bky_hifi_dispatch {
    struct bky_hifi_mailbox_ring *rx;
    struct bky_hifi_dispatch_binding bindings[BKY_HIFI_DISPATCH_STREAMS];
    size_t binding_count;
    bky_hifi_dispatch_other other;
    void *other_context;
    unsigned active;
};
struct bky_hifi_dispatch_result {
    size_t consumed,pcm,other,ignored;
    /* Budget exhaustion is conservative: reschedule once, even if now empty. */
    unsigned reschedule;
    enum bky_hifi_mailbox_status ring_status;
    enum bky_hifi_stream_status stream_status;
};
/* Model/core only: caller must separately prove DSP lifecycle, single-owner
 * mapping, atomic index accesses and cache coherency before live consumption.
 * All bind/drain/stream transitions must be externally serialized. The active
 * flag rejects callback recursion; it is NOT a cross-thread lock.
 * Init/bind perform no shared-memory accesses. Init only on fresh/quiesced
 * storage, never from a callback or while another caller owns the object. */
enum bky_hifi_dispatch_status bky_hifi_dispatch_init(
    struct bky_hifi_dispatch *dispatch,struct bky_hifi_mailbox_ring *rx,
    bky_hifi_dispatch_other other,void *context);
enum bky_hifi_dispatch_status bky_hifi_dispatch_bind(
    struct bky_hifi_dispatch *dispatch,uint16_t device,uint16_t mode,
    struct bky_hifi_stream *stream,const struct bky_hifi_stream_ops *ops);
enum bky_hifi_dispatch_status bky_hifi_dispatch_drain(
    struct bky_hifi_dispatch *dispatch,uint8_t *scratch,size_t capacity,
    size_t budget,uint32_t timestamp,struct bky_hifi_dispatch_result *result);
#endif
