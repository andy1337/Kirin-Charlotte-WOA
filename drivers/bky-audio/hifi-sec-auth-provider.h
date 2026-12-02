/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIFI_SEC_AUTH_PROVIDER_H
#define BKY_HIFI_SEC_AUTH_PROVIDER_H
#include "hifi-sec-auth.h"
#include "itrustee-exchange.h"

/* Portable, synchronous, fixed sec_auth adapter. NOT an availability claim.
 * No discovery, principal proof, TA loading, pages, PnP, IRQ or SMC is supplied.
 * The external owner must authorize the real principal and resident TA, validate
 * all resources/generations, and serialize pool/queue/conduit and this object.
 * All config resource pointers must outlive this object and secure quiescence. */
enum bky_sec_auth_provider_fault {
    BKY_SEC_PROVIDER_OK=0,BKY_SEC_PROVIDER_ARGUMENT,BKY_SEC_PROVIDER_CURRENT,
    BKY_SEC_PROVIDER_PREPARE,BKY_SEC_PROVIDER_REGISTER,BKY_SEC_PROVIDER_EVENT,
    BKY_SEC_PROVIDER_TIMEOUT,BKY_SEC_PROVIDER_BUDGET,BKY_SEC_PROVIDER_AGENT,
    BKY_SEC_PROVIDER_EXCHANGE,BKY_SEC_PROVIDER_UNREGISTER,
    BKY_SEC_PROVIDER_CONTRACT
};
enum bky_sec_auth_provider_wait {
    BKY_SEC_WAIT_EVENT=0,BKY_SEC_WAIT_TIMEOUT,BKY_SEC_WAIT_ERROR
};
struct bky_sec_auth_provider_event {
    uint64_t generation,sequence;
    uint32_t thread;
};
struct bky_sec_auth_provider_config {
    void *context;
    /* Authoritative read-only validation: identity/TA trust, owner lifetime,
     * memory/queue/FFA identity and reset generation; never mint proof here. */
    int (*owner_current)(void *,uint64_t);
    int (*read)(void *,uint64_t,void *,size_t,size_t *);
    /* Register BEFORE publish, latch matching events (including early events).
     * wait must actually block on the registered OS event/deadline. It returns
     * the observed key, not a fabricated wake. TIMEOUT never calls wake.
     * unregister must only detach the local waiter, never cancel secure work.
     * Callbacks finish synchronously; no borrowed callback pointers retained. */
    int (*register_event)(void *,struct bky_sec_auth_provider_event);
    enum bky_sec_auth_provider_wait (*wait_event)(void *,
        struct bky_sec_auth_provider_event,struct bky_sec_auth_provider_event *);
    int (*unregister_event)(void *,struct bky_sec_auth_provider_event);
    struct bky_tee_memory *memory;
    struct bky_tee_queue *queue;
    struct bky_tee_ffa *ffa;
    struct bky_tee_call_io io;
    struct bky_tee_gp_identity identity; /* authorized external owner IDs */
    uint64_t generation;
    unsigned max_steps,ffa_budget; /* 1..256, 1..16, per GP call */
};
struct bky_sec_auth_provider_outcome {
    enum bky_auth_status auth_status;
    struct bky_auth_report auth;
    enum bky_sec_auth_provider_fault fault;
    enum bky_tee_call_status call_status;
    enum bky_tee_exchange_status exchange_status;
    struct bky_auth_result close_result;
    unsigned close_attempted,close_complete,finalized,quarantined;
};
struct bky_sec_auth_provider {
    struct bky_sec_auth_provider_config config;
    struct bky_auth_ops ops;
    struct bky_auth_loader loader;
    struct bky_tee_call call;
    struct bky_tee_exchange exchange;
    struct bky_sec_auth_provider_outcome outcome;
    uint8_t bounce[BKY_AUTH_RESULT_BYTES];
    uint64_t sequence;
    uint32_t session;
    unsigned initialized,opened,active,used,callback_active,validating;
};
/* Fresh or externally proven quiescent storage ONLY. Never reset a quarantined
 * provider/call/exchange/FFA to retry. Guard fields reject recursion, not races. */
enum bky_sec_auth_provider_fault bky_sec_auth_provider_init(
    struct bky_sec_auth_provider *,const struct bky_sec_auth_provider_config *);
/* One-shot outer wrapper. Core close/finalize are void: auth_status/auth retain
 * the authentication result even when close is uncertain. Check BOTH fault and
 * close_complete before treating teardown as complete. Fault retains durable
 * call/exchange/session/leases/slot; no automatic close/free/replay/reinit.
 * A hung external wait/conduit callback is not preempted by step budgets. */
struct bky_sec_auth_provider_outcome bky_sec_auth_provider_load(
    struct bky_sec_auth_provider *,uint64_t image_bytes,uint8_t *scratch,
    size_t scratch_bytes);
#endif
