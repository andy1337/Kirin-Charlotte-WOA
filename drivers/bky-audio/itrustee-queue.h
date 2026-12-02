/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ITRUSTEE_QUEUE_H
#define BKY_ITRUSTEE_QUEUE_H
#include <stddef.h>
#include <stdint.h>

/* Exact captured build: CONFIG_BIG_SESSION unset, MAX_SMC_CMD=18.
 * tc_ns_smc_cmd is packed (89 bytes). Queue is 3248 bytes in a 4KiB page.
 * This is the TEE command queue, NOT HiIPCV230 or the audio DDR mailbox. */
#define BKY_TEE_SLOTS 18u
#define BKY_TEE_COMMAND_BYTES 89u
#define BKY_TEE_QUEUE_BYTES 3248u
#define BKY_TEE_QUEUE_PAGE_BYTES 4096u
#define BKY_TEE_IN_BITMAP 0u
#define BKY_TEE_DOING_BITMAP 8u
#define BKY_TEE_OUT_BITMAP 16u
#define BKY_TEE_LOCK 24u
#define BKY_TEE_IN_COMMANDS 32u
#define BKY_TEE_OUT_COMMANDS 1640u
#define BKY_TEE_COMMAND_RET 64u
#define BKY_TEE_COMMAND_EVENT 68u
#define BKY_TEE_PENDING UINT32_C(0xffff2000)
#define BKY_TEE_PENDING2 UINT32_C(0xffff2001)

enum bky_tee_queue_status {
    BKY_TEE_QUEUE_OK=0,BKY_TEE_QUEUE_ARGUMENT,BKY_TEE_QUEUE_NOT_CURRENT,
    BKY_TEE_QUEUE_BUSY,BKY_TEE_QUEUE_FULL,BKY_TEE_QUEUE_STALE,
    BKY_TEE_QUEUE_BAD_STATE,BKY_TEE_QUEUE_WAIT,BKY_TEE_QUEUE_PENDING,
    BKY_TEE_QUEUE_PROTOCOL
};
enum bky_tee_slot_state {
    BKY_TEE_SLOT_FREE=0,BKY_TEE_SLOT_RESERVED,BKY_TEE_SLOT_SUBMITTED,
    BKY_TEE_SLOT_PENDING
};
struct bky_tee_token { uint64_t generation,ticket;uint32_t slot; };
struct bky_tee_queue_io {
    void *context;
    /* Platform validates registered command-page identity, mapping/cache
     * contract and generation. No caller boolean may manufacture ownership. */
    int (*current)(void *,uint64_t generation);
    /* Try once; no unbounded spin. Must acquire the SAME atomic shared lock
     * used by secure world at +24, including acquire/release/cache semantics.
     * Its implementation is platform work, not emulated by local spinlocks. */
    int (*try_lock)(void *);
    void (*unlock)(void *);
    uint32_t (*read32)(void *,uint32_t offset);
    void (*write32)(void *,uint32_t offset,uint32_t value);
    /* Packed 89-byte entries need byte-safe copies, never unaligned loads. */
    void (*copy_from)(void *,uint32_t offset,uint8_t *out,size_t bytes);
    void (*copy_to)(void *,uint32_t offset,const uint8_t *in,size_t bytes);
    /* Repeatable acquire/release MEMORY BARRIERS, not lock/refcount pairs.
     * try_lock/unlock alone are the paired shared-lock operations.
     * Registered coherent/uncached memory contract is a prerequisite.
     * Ordinary CPU barriers alone cannot fix non-coherent shared memory. */
    void (*acquire)(void *);
    void (*release)(void *);
};
struct bky_tee_queue {
    struct bky_tee_queue_io io;
    uint64_t generation;
    /* Owner-lifetime monotonic counter survives detach/reattach and never
     * resets while old tokens/callbacks may exist. Externally serialized. */
    uint64_t *ticket_counter;
    uint64_t tickets[BKY_TEE_SLOTS];
    enum bky_tee_slot_state states[BKY_TEE_SLOTS];
    unsigned active;
};
/* Attach to an already registered and owned queue, without initializing or
 * clearing any shared byte. Fresh/quiesced local object only. Each process
 * has one owner. All calls externally serialized; active rejects recursion.
 * This module DOES NOT map/register a page or issue SMC/FF-A. */
enum bky_tee_queue_status bky_tee_queue_attach(struct bky_tee_queue *queue,
    const struct bky_tee_queue_io *io,uint64_t generation,
    uint64_t *owner_lifetime_ticket_counter);
enum bky_tee_queue_status bky_tee_queue_reserve(struct bky_tee_queue *queue,
    const uint8_t command[BKY_TEE_COMMAND_BYTES],struct bky_tee_token *token);
/* RESERVED -> SUBMITTED is separate so platform auth/integrity preparation
 * can finish before the secure consumer sees doing cleared. Then ring doorbell
 * through the platform; failed doorbell does NOT undo or reallocate this slot. */
enum bky_tee_queue_status bky_tee_queue_publish(struct bky_tee_queue *queue,
    struct bky_tee_token token);
enum bky_tee_queue_status bky_tee_queue_response(struct bky_tee_queue *queue,
    struct bky_tee_token token,uint8_t response[BKY_TEE_COMMAND_BYTES]);
/* Only after pending agent/event work is complete and the same generation
 * still owns the slot. Reuses secure out entry as vendor does, not a new slot. */
enum bky_tee_queue_status bky_tee_queue_resume(struct bky_tee_queue *queue,
    struct bky_tee_token token);
/* No timeout/free/reset API: outstanding memory stays owned until a terminal
 * response or independently proven secure quiescence. Local init is NOT abort. */
#endif
