/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ITRUSTEE_EXCHANGE_H
#define BKY_ITRUSTEE_EXCHANGE_H
#include "itrustee-call.h"
#include "itrustee-ffa.h"

enum bky_tee_exchange_status {
    BKY_TEE_EXCHANGE_OK=0,BKY_TEE_EXCHANGE_ARGUMENT,BKY_TEE_EXCHANGE_BUSY,
    BKY_TEE_EXCHANGE_MORE,BKY_TEE_EXCHANGE_WAIT,BKY_TEE_EXCHANGE_AGENT,
    BKY_TEE_EXCHANGE_FAULT
};
enum bky_tee_exchange_state {
    BKY_TEE_EXCHANGE_EMPTY=0,BKY_TEE_EXCHANGE_SUBMIT,
    BKY_TEE_EXCHANGE_KICK,BKY_TEE_EXCHANGE_FFA,
    BKY_TEE_EXCHANGE_WAITING,BKY_TEE_EXCHANGE_AGENT_WORK,
    BKY_TEE_EXCHANGE_DONE,BKY_TEE_EXCHANGE_BROKEN
};
struct bky_tee_exchange {
    struct bky_tee_call *call;
    struct bky_tee_ffa *ffa;
    uint32_t thread,payload[5],secure_reply[4];
    enum bky_tee_exchange_state state;
    enum bky_tee_call_status call_status;
    enum bky_tee_ffa_status ffa_status;
    unsigned active;
};
/* Nonblocking owner-thread glue. A prepared fixed sec_auth call and idle
 * FF-A engine MUST have the same registered owner/generation. All pool/queue/
 * conduit operations externally serialized. One exchange owns the engine
 * until DONE or externally proven secure quiescence. Fresh storage only.
 * No PnP, IRQ handler, timer, cancellation or scheduling thread is created. */
enum bky_tee_exchange_status bky_tee_exchange_begin(struct bky_tee_exchange *,
    struct bky_tee_call *,struct bky_tee_ffa *);
/* At most call_budget synchronous secure register calls. Budget limits
 * returned-call retries, NOT wall time of an SMC that never returns.
 * On WAIT/AGENT owner must block on its real event/agent workers, not busy-poll.
 * Fault never frees memory/slots or claims cancellation succeeded. */
enum bky_tee_exchange_status bky_tee_exchange_step(struct bky_tee_exchange *,
    unsigned call_budget);
/* Invoke only after a real matching notification/timer scheduling event,
 * serialized by platform owner. No fabricated timeout-as-success semantics. */
enum bky_tee_exchange_status bky_tee_exchange_wake(struct bky_tee_exchange *);
/* Invoke after provider has handled the specific GP pending request/agent
 * and committed its reply. Resumes retained queue slot; never resubmits data. */
enum bky_tee_exchange_status bky_tee_exchange_agent_done(struct bky_tee_exchange *);
#endif
