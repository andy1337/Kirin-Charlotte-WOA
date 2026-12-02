/* SPDX-License-Identifier: MIT */
#ifndef BKY_HUFS_PROBE_H
#define BKY_HUFS_PROBE_H
#include <stdint.h>
#include <stddef.h>

/* Exactly one owned slot. No assumptions about the vendor's other-slot stride. */
#define BKY_UFS_BLOCK_BYTES 4096u
#define BKY_UFS_MAX_TRANSFER (128u * 1024u)
#define BKY_UFS_MAX_BLOCKS (BKY_UFS_MAX_TRANSFER / BKY_UFS_BLOCK_BYTES)
#define BKY_UFS_DMA_HEADER_BYTES 8192u
#define BKY_UFS_DMA_BYTES (BKY_UFS_DMA_HEADER_BYTES + BKY_UFS_MAX_TRANSFER)
#define BKY_UFS_DMA_LOW UINT64_C(0xd0200000)
#define BKY_UFS_DMA_HIGH UINT64_C(0xd41fffff)
#define BKY_UFS_LAST_LBA UINT64_C(125014015)
/* Physical LUN3 super = [326656,2719231]. Scratch is 1GiB+16MiB into
   that user-authorized partition, beyond the 1GiB PE staging prefix. */
#define BKY_UFS_SCRATCH_LBA UINT64_C(592896)
enum bky_ufs_probe {
    BKY_UFS_NOP, BKY_UFS_CAPACITY, BKY_UFS_GPT, BKY_UFS_SUPER_ENTRY,
    BKY_UFS_SCRATCH_READ, BKY_UFS_SCRATCH_WRITE, BKY_UFS_SCRATCH_FLUSH,
    BKY_UFS_PROBE_COUNT
};
struct bky_ufs_io {
    void *context;
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
    int (*delay)(void *, uint32_t);
    void (*barrier)(void *);
};
struct bky_ufs_probe_state {
    struct bky_ufs_io io;
    uint8_t *memory;
    uint64_t dma;
    unsigned faulted, submitted, restored;
    uint32_t ocs;
    unsigned phase, response_valid;
    unsigned scratch_authorized,scratch_written;
    unsigned persistent,owned;
    uint8_t tag;
};
/* Fixed diagnostic commands only. The sole WRITE(10) destination is the
   compile-time scratch block, never a caller-selected address or payload. */
int bky_ufs_probe_build(uint8_t *memory, uint64_t dma,
                        enum bky_ufs_probe probe, uint8_t tag);
int bky_ufs_probe_run(struct bky_ufs_probe_state *, enum bky_ufs_probe, uint8_t);
/* Nonblocking LUN3 I/O. Poll returns 1 while pending, 0 only
   after a valid response AND restoration; a negative result closes ownership. */
int bky_ufs_read_begin(struct bky_ufs_probe_state *, uint64_t lba, uint8_t tag);
int bky_ufs_write_begin(struct bky_ufs_probe_state *, uint64_t lba,uint8_t tag,const uint8_t *data);
int bky_ufs_flush_begin(struct bky_ufs_probe_state *,uint8_t tag);
int bky_ufs_read_blocks_begin(struct bky_ufs_probe_state *,uint64_t lba,uint32_t blocks,uint8_t tag);
int bky_ufs_read_blocks_flags_begin(struct bky_ufs_probe_state *,uint64_t lba,uint32_t blocks,uint8_t tag,uint8_t flags);
int bky_ufs_write_blocks_begin(struct bky_ufs_probe_state *,uint64_t lba,uint32_t blocks,uint8_t tag,const uint8_t *data);
/* After the passive probes, retain the private, interrupt-disabled list across
   completed commands. No additional slots or vendor stride are assumed. */
int bky_ufs_enable_persistent(struct bky_ufs_probe_state *);
int bky_ufs_release(struct bky_ufs_probe_state *);
int bky_ufs_read_poll(struct bky_ufs_probe_state *);
void bky_ufs_read_timeout(struct bky_ufs_probe_state *);
int bky_ufs_capacity_matches(const uint8_t *data);
uint32_t bky_ufs_crc32(const uint8_t *data, size_t bytes);
int bky_ufs_super_scratch_allowed(const uint8_t *entry_page);
int bky_ufs_scratch_matches(const uint8_t *data);
#endif
