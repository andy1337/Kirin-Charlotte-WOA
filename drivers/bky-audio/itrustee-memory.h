/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ITRUSTEE_MEMORY_H
#define BKY_ITRUSTEE_MEMORY_H
#include <stddef.h>
#include <stdint.h>
#define BKY_TEE_MEMORY_POOL_BYTES 0x400000u
#define BKY_TEE_MEMORY_PAGE_BYTES 4096u
#define BKY_TEE_MEMORY_PAGES 1024u
#define BKY_TEE_MEMORY_LEASES 80u

enum bky_tee_memory_status {
    BKY_TEE_MEMORY_OK=0,BKY_TEE_MEMORY_ARGUMENT,BKY_TEE_MEMORY_NOT_CURRENT,
    BKY_TEE_MEMORY_BUSY,BKY_TEE_MEMORY_FULL,BKY_TEE_MEMORY_STALE,
    BKY_TEE_MEMORY_BAD_STATE
};
enum bky_tee_memory_state {
    BKY_TEE_MEMORY_LOCAL=0,BKY_TEE_MEMORY_REGISTERING,
    BKY_TEE_MEMORY_REGISTERED,BKY_TEE_MEMORY_UNCERTAIN,
    BKY_TEE_MEMORY_QUIESCED
};
struct bky_tee_memory_token { uint64_t generation,ticket;uint32_t entry; };
struct bky_tee_memory_lease {
    uint64_t ticket;uint32_t page,pages,requested;unsigned in_flight;
};
struct bky_tee_memory_ops {
    void *context;
    /* Owner must serialize all calls and pin generation until operation end.
     * No secure provider may retain a pointer beyond a completed transaction. */
    int (*current)(void *,uint64_t generation);
    /* Only fresh OS-allocated normal-world pool, NEVER vendor reserved RAM.
     * Must erase and commit writes to approved coherency domain before return.
     * Returns nonzero ONLY on completed erase/sync; failure poisons the pool
     * and retains the allocation, never reuses uncleared memory. */
    int (*erase)(void *,uint32_t offset,uint32_t bytes);
};
struct bky_tee_memory {
    struct bky_tee_memory_ops ops;
    uint64_t physical,generation,*ticket_counter;
    uint32_t allocated[32];
    struct bky_tee_memory_lease leases[BKY_TEE_MEMORY_LEASES];
    enum bky_tee_memory_state state;
    unsigned active;
};
/* Fresh/quiesced local descriptor only. Does NOT register, map, free or erase
 * memory; owner proves OS allocation identity and physical/cache correctness. */
enum bky_tee_memory_status bky_tee_memory_init(struct bky_tee_memory *,
    const struct bky_tee_memory_ops *,uint64_t generation,uint64_t physical,
    uint64_t *owner_lifetime_tickets);
/* Mark BEFORE sending registration. Failure/pending retains whole pool.
 * Only terminal successful registration can promote to REGISTERED. */
enum bky_tee_memory_status bky_tee_memory_begin_registration(struct bky_tee_memory *);
enum bky_tee_memory_status bky_tee_memory_registered(struct bky_tee_memory *);
enum bky_tee_memory_status bky_tee_memory_alloc(struct bky_tee_memory *,
    size_t bytes,struct bky_tee_memory_token *,uint64_t *physical,uint32_t *offset);
/* Pin BEFORE publishing command. Pending/timeouts MUST NOT call complete.
 * complete only after validated terminal response, matched slot/token/generation. */
enum bky_tee_memory_status bky_tee_memory_pin(struct bky_tee_memory *,struct bky_tee_memory_token);
enum bky_tee_memory_status bky_tee_memory_complete(struct bky_tee_memory *,struct bky_tee_memory_token);
enum bky_tee_memory_status bky_tee_memory_free(struct bky_tee_memory *,struct bky_tee_memory_token);
/* Blocks reuse immediately, but does not prove secure quiescence. Existing
 * registrations/allocations cannot be freed by this operation. */
void bky_tee_memory_uncertain(struct bky_tee_memory *);
/* Strict disposal gate: only never-registered LOCAL pools with no leases may
 * be disposed. Registered/uncertain pools deliberately remain pinned until an
 * actual secure unregister/quiescence protocol is implemented and validated. */
int bky_tee_memory_disposable(const struct bky_tee_memory *);
#endif
