/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ITRUSTEE_FFA_H
#define BKY_ITRUSTEE_FFA_H
#include <stdint.h>
#define BKY_TEE_FFA_ERROR UINT32_C(0x84000060)
#define BKY_TEE_FFA_INTERRUPT UINT32_C(0x84000062)
#define BKY_TEE_FFA_RUN UINT32_C(0x8400006d)
#define BKY_TEE_FFA_DIRECT_REQ UINT32_C(0x8400006f)
#define BKY_TEE_FFA_DIRECT_RESP UINT32_C(0x84000070)
#define BKY_TEE_TSP_REQUEST UINT32_C(0xb2000008)

enum bky_tee_ffa_status {
    BKY_TEE_FFA_OK=0,BKY_TEE_FFA_ARGUMENT,BKY_TEE_FFA_NOT_CURRENT,
    BKY_TEE_FFA_BUSY,BKY_TEE_FFA_MORE,BKY_TEE_FFA_TRANSPORT_ERROR,
    BKY_TEE_FFA_PROTOCOL,BKY_TEE_FFA_SECURE_ERROR,BKY_TEE_FFA_UNCERTAIN
};
enum bky_tee_ffa_state {
    BKY_TEE_FFA_IDLE=0,BKY_TEE_FFA_ACTIVE,BKY_TEE_FFA_SUSPENDED,
    BKY_TEE_FFA_RESPONSE,BKY_TEE_FFA_FAULT
};
struct bky_tee_ffa_identity {
    uint16_t source,destination;
    uint8_t partition_uuid[16]; /* raw vendor ffa_device_id byte convention */
    uint64_t generation;
};
struct bky_tee_ffa_ops {
    void *context;
    /* Platform must validate FF-A discovery UUID, source ID, API support,
     * active reset generation and OS-approved secure conduit BEFORE attach. */
    int (*current)(void *,const struct bky_tee_ffa_identity *);
    /* Synchronous register call. No retry on callback error: execution may
     * already have reached secure world. Fault pins all related memory.
     * Callback return is NOT a timeout mechanism for an unreturned SMC. */
    int (*call)(void *,const uint32_t request[8],uint32_t response[8]);
};
struct bky_tee_ffa {
    struct bky_tee_ffa_ops ops;
    struct bky_tee_ffa_identity identity;
    uint32_t next[8],response[8];
    int32_t ffa_error;
    enum bky_tee_ffa_state state;
    unsigned active,request_outstanding,wait_secure;
};
/* Local init only: no discovery or SMC. Identity is checked against iTrustee
 * bytes from vendor ffa_abi.c, never PLATDRV/USB. Fresh/quiesced storage only. */
enum bky_tee_ffa_status bky_tee_ffa_attach(struct bky_tee_ffa *,
    const struct bky_tee_ffa_ops *,const struct bky_tee_ffa_identity *);
/* Payload is the already encoded vendor data0..4, fixed TSP_REQUEST in data4.
 * wait_secure reproduces vendor loop on TSP_REQUEST, but via budgeted steps.
 * Budget exhaustion retains exact RUN/direct-resume state; do not start a new
 * request or release pages. Only the platform owns agents/GP pending/events. */
enum bky_tee_ffa_status bky_tee_ffa_start(struct bky_tee_ffa *,
    const uint32_t payload[5],unsigned wait_secure);
enum bky_tee_ffa_status bky_tee_ffa_step(struct bky_tee_ffa *,unsigned call_budget);
/* A direct FF-A response is transport completion, NOT GP/DSP completion.
 * inspect response[3..7] through the original vendor reply mapping. */
#endif
