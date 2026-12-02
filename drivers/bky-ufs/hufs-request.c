/* SPDX-License-Identifier: MIT */
#include "hufs-request.h"
#include <string.h>
static int next(struct bky_ufs_request *q,struct bky_ufs_probe_state *s){
    if(q->kind==BKY_SCSI_FLUSH || q->flushing){
        int r=bky_ufs_flush_begin(s,(uint8_t)(s->tag+1));
        if(r)return r;
        q->pending=1;return 1;
    }
    while(q->kind==BKY_SCSI_READ && q->done<q->length && q->policy){
        uint64_t lba=q->lba+q->done/BKY_UFS_BLOCK_BYTES;
        int r=bky_policy_read(q->policy,lba,q->buffer+q->done);
        if(r<0)return r;
        if(!r)break;
        q->done+=BKY_UFS_BLOCK_BYTES;q->cached_blocks++;
    }
    if(q->done==q->length)return 0;
    uint64_t lba=q->lba+q->done/BKY_UFS_BLOCK_BYTES;
    uint32_t blocks=(q->length-q->done)/BKY_UFS_BLOCK_BYTES;
    /* Stop hardware reads at the start of the synthetic backup GPT area. */
    if(q->kind==BKY_SCSI_READ && q->policy && lba<=BKY_POLICY_LAST-34 &&
       (uint64_t)blocks>BKY_POLICY_LAST-33-lba)blocks=(uint32_t)(BKY_POLICY_LAST-33-lba);
    q->chunk=blocks*BKY_UFS_BLOCK_BYTES;
    int r=q->kind==BKY_SCSI_WRITE?
        bky_ufs_write_blocks_begin(s,lba,blocks,(uint8_t)(s->tag+1),q->buffer+q->done):
        bky_ufs_read_blocks_flags_begin(s,lba,blocks,(uint8_t)(s->tag+1),q->fua?8:0);
    if(r)return r;
    q->pending=1;return 1;
}
int bky_ufs_request_begin(struct bky_ufs_request *q,struct bky_ufs_probe_state *s,
                         const struct bky_scsi_plan *p,const uint8_t *policy,uint8_t *buffer){
    if(!q || !s || !p || s->phase || s->faulted)return -1;
    if(p->kind!=BKY_SCSI_READ && p->kind!=BKY_SCSI_WRITE && p->kind!=BKY_SCSI_FLUSH)return -1;
    if(p->kind!=BKY_SCSI_FLUSH && (!buffer || !p->length ||
       p->length>BKY_UFS_MAX_TRANSFER || p->length%BKY_UFS_BLOCK_BYTES ||
       p->lba>BKY_UFS_LAST_LBA || p->length/BKY_UFS_BLOCK_BYTES-1>BKY_UFS_LAST_LBA-p->lba))return -1;
    if(p->kind==BKY_SCSI_WRITE && !bky_policy_writable(policy,p->lba,p->length/BKY_UFS_BLOCK_BYTES))return -1;
    memset(q,0,sizeof(*q));q->kind=p->kind;q->lba=p->lba;
    q->length=p->length;q->buffer=buffer;q->policy=policy;q->fua=p->fua;
    return next(q,s);
}
int bky_ufs_request_poll(struct bky_ufs_request *q,struct bky_ufs_probe_state *s){
    if(!q || !s || !q->pending)return -1;
    int r=bky_ufs_read_poll(s);if(r)return r;
    q->pending=0;
    if(q->kind==BKY_SCSI_FLUSH || q->flushing){q->flushes++;return 0;}
    if(q->kind==BKY_SCSI_READ){
        memcpy(q->buffer+q->done,s->memory+BKY_UFS_DMA_HEADER_BYTES,q->chunk);q->media_reads++;
    }else q->media_writes++;
    q->done+=q->chunk;
    if(q->done==q->length && q->kind==BKY_SCSI_WRITE && q->fua){q->flushing=1;return next(q,s);}
    return next(q,s);
}
