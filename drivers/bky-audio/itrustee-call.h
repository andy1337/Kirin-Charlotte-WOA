/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ITRUSTEE_CALL_H
#define BKY_ITRUSTEE_CALL_H
#include "itrustee-memory.h"
#include "itrustee-gp.h"

enum bky_tee_call_status {
    BKY_TEE_CALL_OK=0,BKY_TEE_CALL_ARGUMENT,BKY_TEE_CALL_BAD_STATE,
    BKY_TEE_CALL_NOT_CURRENT,BKY_TEE_CALL_MEMORY,BKY_TEE_CALL_IO,
    BKY_TEE_CALL_QUEUE,BKY_TEE_CALL_WAIT,BKY_TEE_CALL_PENDING,
    BKY_TEE_CALL_PROTOCOL,BKY_TEE_CALL_BUSY
};
enum bky_tee_call_state {
    BKY_TEE_CALL_EMPTY=0,BKY_TEE_CALL_PREPARED,BKY_TEE_CALL_PUBLISHED,
    BKY_TEE_CALL_AGENT,BKY_TEE_CALL_DONE,BKY_TEE_CALL_FAULT
};
struct bky_tee_call_io {
    void *context;
    int (*current)(void *,uint64_t generation);
    /* Must also serialize against the secure conduit: a returned command
     * result does not authorize freeing an interrupted FFA_RUN context. */
    int (*conduit_idle)(void *);
    int (*copy_to)(void *,uint32_t offset,const uint8_t *source,size_t bytes);
    int (*copy_from)(void *,uint32_t offset,uint8_t *target,size_t bytes);
    void (*release)(void *);
    void (*acquire)(void *);
};
struct bky_tee_call_buffer {
    struct bky_tee_memory_token lease;
    struct bky_auth_pool_span span;
    uint32_t offset;
    unsigned allocated,pinned;
};
struct bky_tee_call {
    struct bky_tee_memory *memory;
    struct bky_tee_queue *queue;
    struct bky_tee_call_io io;
    struct bky_auth_operation operation;
    enum bky_auth_command command;
    enum bky_tee_gp_action action;
    struct bky_tee_call_buffer buffers[5]; /* four parameters + operation */
    uint8_t command_wire[BKY_TEE_COMMAND_BYTES];
    struct bky_tee_token queue_token;
    struct bky_tee_gp_result result;
    enum bky_tee_call_state state;
    unsigned active;
};
/* Internal INVOKE transaction joining real GP encoders, pool leases and queue.
 * No arbitrary TA/UUID, no allocation of hardware pages, no doorbell or SMC.
 * External owner serializes all call/queue/pool/conduit operations. Structs
 * and output buffers must remain live until DONE or secure quiescence.
 * prepare copies all input buffers to pool before returning. Failure before
 * queue reserve can release local leases. Once reserved, any uncertainty
 * preserves all memory; no forced cleanup or timeout-as-success path exists. */
void bky_tee_call_init(struct bky_tee_call *call);
enum bky_tee_call_status bky_tee_call_prepare(struct bky_tee_call *call,
    struct bky_tee_memory *memory,struct bky_tee_queue *queue,
    const struct bky_tee_call_io *io,const struct bky_tee_gp_identity *identity,
    enum bky_auth_command command,const struct bky_auth_operation *operation);
/* Fixed LOGIN_IDENTIFY and no-parameter CloseSession use the same lease/
 * pending lifetime. Open takes a zero-session identity; successful result
 * returns the assigned session. Provider must authorize the principal and
 * establish resident sec_auth or trusted TA load before submitting. */
enum bky_tee_call_status bky_tee_call_prepare_open(struct bky_tee_call *call,
    struct bky_tee_memory *memory,struct bky_tee_queue *queue,
    const struct bky_tee_call_io *io,const struct bky_tee_gp_identity *identity);
enum bky_tee_call_status bky_tee_call_prepare_close(struct bky_tee_call *call,
    struct bky_tee_memory *memory,struct bky_tee_queue *queue,
    const struct bky_tee_call_io *io,const struct bky_tee_gp_identity *identity);
enum bky_tee_call_status bky_tee_call_submit(struct bky_tee_call *call);
enum bky_tee_call_status bky_tee_call_poll(struct bky_tee_call *call);
/* Pending/agent work must be completed by the provider before this call.
 * Reuses exact retained slot; provider then rings existing FF-A engine. */
enum bky_tee_call_status bky_tee_call_resume(struct bky_tee_call *call);
#endif
