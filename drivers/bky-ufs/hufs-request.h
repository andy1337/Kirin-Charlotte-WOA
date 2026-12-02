/* SPDX-License-Identifier: MIT */
#ifndef BKY_HUFS_REQUEST_H
#define BKY_HUFS_REQUEST_H
#include "hufs-scsi.h"
/* One outstanding SRB. Cached GPT prefixes/suffixes are split away from DMA,
   so even a read spanning a GPT boundary never exposes the physical table. */
struct bky_ufs_request {
    enum bky_scsi_kind kind;
    uint64_t lba;
    uint32_t length,done,chunk;
    uint32_t media_reads,media_writes,flushes,cached_blocks;
    uint8_t *buffer;
    const uint8_t *policy;
    unsigned fua,flushing,pending;
};
/* 0 = complete, 1 = outstanding hardware command, negative = failure. */
int bky_ufs_request_begin(struct bky_ufs_request *,struct bky_ufs_probe_state *,
                         const struct bky_scsi_plan *,const uint8_t *policy,uint8_t *buffer);
int bky_ufs_request_poll(struct bky_ufs_request *,struct bky_ufs_probe_state *);
#endif
