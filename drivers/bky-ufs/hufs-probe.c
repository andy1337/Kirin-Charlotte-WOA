/* SPDX-License-Identifier: MIT
 * Windows bring-up transport derived from the board's validated UEFI sequence.
 * No caller CDB, HCE/UIC/reset, doorbell clear or command retry.
 * An explicitly enabled diagnostic may write one fixed super scratch block.
 */
#include "hufs-probe.h"
#include <string.h>

static void le32(uint8_t *p, uint32_t n) {
    for (unsigned i=0;i<4;i++) { p[i]=(uint8_t)n; n>>=8; }
}
static uint32_t getle32(const uint8_t *p) {
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static void be32(uint8_t *p, uint32_t n) {
    for (unsigned i=4;i>0;i--) { p[i-1]=(uint8_t)n; n>>=8; }
}
static uint8_t scratch_byte(unsigned i) {
    static const char signature[]="BKYUFS v77 fixed super scratch persistence test\n";
    return i<sizeof(signature)-1 ? (uint8_t)signature[i] :
           (uint8_t)((i*37u+(i>>5)*11u)^0xa7u);
}
int bky_ufs_scratch_matches(const uint8_t *d) {
    if (!d) return 0;
    for (unsigned i=0;i<4096;i++) if (d[i]!=scratch_byte(i)) return 0;
    return 1;
}
int bky_ufs_super_scratch_allowed(const uint8_t *d) {
    /* GPT entry 84 lies at byte2432 in physical LBA4. Validate the complete
       saved page, the exact super bounds, and its UTF16 name before writes. */
    if (!d || bky_ufs_crc32(d,4096)!=0xa54ffd40u) return 0;
    const uint8_t *e=d+2432;
    return getle32(e+32)==326656 && !getle32(e+36) &&
           getle32(e+40)==2719231 && !getle32(e+44) &&
           !memcmp(e+56,"s\0u\0p\0e\0r\0\0\0",12) &&
           BKY_UFS_SCRATCH_LBA>=326656+262144 &&
           BKY_UFS_SCRATCH_LBA<=2719231;
}
int bky_ufs_probe_build(uint8_t *m, uint64_t dma, enum bky_ufs_probe p, uint8_t tag) {
    uint8_t *c;
    uint64_t cmd=dma+4096, data=dma+8192;
    uint32_t bytes=p==BKY_UFS_CAPACITY?32:
                   p==BKY_UFS_NOP || p==BKY_UFS_SCRATCH_FLUSH?0:4096;
    if (!m || dma<BKY_UFS_DMA_LOW || dma>BKY_UFS_DMA_HIGH-(BKY_UFS_DMA_BYTES-1) ||
        (dma&4095) || p<BKY_UFS_NOP || p>=BKY_UFS_PROBE_COUNT) return -1;
    /* The data area is overwritten by DMA or copied from the write buffer.
       Avoid clearing 128KiB of noncached RAM for every metadata read. */
    memset(m,0,BKY_UFS_DMA_HEADER_BYTES); c=m+4096;
    le32(m,0x11000000u|(!bytes?0:p==BKY_UFS_SCRATCH_WRITE?0x02000000u:0x04000000u));
    le32(m+8,15); le32(m+16,(uint32_t)cmd); le32(m+20,(uint32_t)(cmd>>32));
    le32(m+24,(8u<<16)|(p==BKY_UFS_NOP?8u:16u)); c[3]=tag;
    if (p==BKY_UFS_NOP) return 0;
    c[0]=1; c[1]=!bytes?0:p==BKY_UFS_SCRATCH_WRITE?0x20:0x40;
    c[2]=3; be32(c+12,bytes);
    if (p==BKY_UFS_SCRATCH_FLUSH) { c[16]=0x35; return 0; }
    le32(m+28,(32u<<16)|1u);
    if (p==BKY_UFS_CAPACITY) { c[16]=0x9e; c[17]=0x10; c[29]=32; }
    else {
        uint32_t lba=p==BKY_UFS_GPT?1:p==BKY_UFS_SUPER_ENTRY?4:(uint32_t)BKY_UFS_SCRATCH_LBA;
        c[16]=p==BKY_UFS_SCRATCH_WRITE?0x2a:0x28;
        be32(c+18,lba);c[24]=1;
        if (p==BKY_UFS_SCRATCH_WRITE)
            for (unsigned i=0;i<4096;i++) m[8192+i]=scratch_byte(i);
    }
    le32(c+128,(uint32_t)data); le32(c+132,(uint32_t)(data>>32));
    le32(c+140,bytes-1);
    return 0;
}
static int wait_zero(struct bky_ufs_probe_state *s, uint32_t off, uint32_t mask) {
    /* PASSIVE_LEVEL callback only. Sleeps rather than spinning for one second. */
    for (unsigned i=0;i<1000;i++) {
        if (!(s->io.read(s->io.context,off)&mask)) return 0;
        if (s->io.delay(s->io.context,1000)) return -1;
    }
    return -1;
}
int bky_ufs_probe_run(struct bky_ufs_probe_state *s, enum bky_ufs_probe p, uint8_t tag) {
    uint32_t lo,hi,run;
    uint8_t *r;
    int valid;
    if (!s || !s->io.read || !s->io.write || !s->io.delay || !s->io.barrier ||
        s->faulted || (s->submitted && !s->restored)) return -1;
    if ((p==BKY_UFS_SCRATCH_WRITE && (!s->scratch_authorized || s->scratch_written)) ||
        (p==BKY_UFS_SCRATCH_FLUSH && (!s->scratch_authorized || !s->scratch_written))) return -1;
    if (bky_ufs_probe_build(s->memory,s->dma,p,tag)) return -1;
    s->submitted=0; s->restored=0;
    /* Only the firmware's known EBS-stopped, interrupt-disabled ownership. */
    if (s->io.read(s->io.context,0x00)!=0x1187101f ||
        s->io.read(s->io.context,0x08)!=0x300 ||
        s->io.read(s->io.context,0x34)!=1 ||
        (s->io.read(s->io.context,0x30)&15)!=15 ||
        s->io.read(s->io.context,0x24)!=0 ||
        s->io.read(s->io.context,0x58)!=0 ||
        s->io.read(s->io.context,0x78)!=0 ||
        s->io.read(s->io.context,0x80)!=0) return -2;
    for (unsigned i=0;i<8;i++)
        if (s->io.read(s->io.context,0x2014+i*0x80) ||
            s->io.read(s->io.context,0x201c+i*0x80)) return -2;
    lo=s->io.read(s->io.context,0x50); hi=s->io.read(s->io.context,0x54);
    run=s->io.read(s->io.context,0x60);
    if (lo!=0x4afa1000 || hi || run) return -2;
    s->io.barrier(s->io.context);
    /* Ownership is now changed; every later failure permanently pins memory. */
    s->faulted=1;
    s->io.write(s->io.context,0x50,(uint32_t)s->dma);
    s->io.write(s->io.context,0x54,(uint32_t)(s->dma>>32));
    if (s->io.read(s->io.context,0x50)!=(uint32_t)s->dma ||
        s->io.read(s->io.context,0x54)!=(uint32_t)(s->dma>>32)) return -3;
    s->io.write(s->io.context,0x60,1);
    if (s->io.read(s->io.context,0x60)!=1) return -3;
    s->submitted=1;
    if (p==BKY_UFS_SCRATCH_WRITE) s->scratch_written=1;
    s->io.write(s->io.context,0x58,1);
    if (wait_zero(s,0x58,1)) return -4;
    s->io.barrier(s->io.context);
    s->ocs=getle32(s->memory+8)&255; r=s->memory+4096+32;
    valid=s->ocs==0 && r[0]==(p==BKY_UFS_NOP?0x20:0x21) &&
          r[3]==tag && r[6]==0 && r[8]==0 && r[10]==0 && r[11]==0;
    if (p!=BKY_UFS_NOP)
        valid=valid && r[1]==0 && r[2]==3 && r[7]==0 &&
              r[12]==0 && r[13]==0 && r[14]==0 && r[15]==0 && r[32]==0 && r[33]==0;
    s->io.write(s->io.context,0x60,0);
    if (wait_zero(s,0x60,1) || s->io.read(s->io.context,0x58)) return -4;
    s->io.write(s->io.context,0x50,lo); s->io.write(s->io.context,0x54,hi);
    if (s->io.read(s->io.context,0x50)!=lo || s->io.read(s->io.context,0x54)!=hi ||
        s->io.read(s->io.context,0x60)!=run) return -3;
    s->restored=1;
    /* Even a fully restored malformed/device-error response closes the session. */
    s->faulted=!valid;
    return valid?0:-5;
}
int bky_ufs_capacity_matches(const uint8_t *d) {
    uint64_t last=0; uint32_t block=0;
    for (unsigned i=0;i<8;i++) last=(last<<8)|d[i];
    for (unsigned i=8;i<12;i++) block=(block<<8)|d[i];
    return last==BKY_UFS_LAST_LBA && block==4096;
}
uint32_t bky_ufs_crc32(const uint8_t *p, size_t bytes) {
    uint32_t c=~0u;
    while (bytes--) {
        c^=*p++;
        for (unsigned i=0;i<8;i++) c=(c>>1)^(0xedb88320u&((uint32_t)0-(c&1)));
    }
    return ~c;
}

static int io_begin(struct bky_ufs_probe_state *s,uint64_t lba,uint32_t blocks,uint8_t tag,const uint8_t *data,int operation,uint8_t flags) {
    if (!s || !s->io.read || !s->io.write || !s->io.barrier || s->faulted ||
        s->phase || (s->submitted && !s->restored) || lba>BKY_UFS_LAST_LBA) return -1;
    if(operation!=2 && (!blocks || blocks>BKY_UFS_MAX_BLOCKS || blocks-1>BKY_UFS_LAST_LBA-lba))return -1;
    uint32_t bytes=operation==2?0:blocks*BKY_UFS_BLOCK_BYTES;
    uint64_t last=operation==2?lba:lba+blocks-1;
    if (operation==1 && (!data || !((lba>=326656 && last<=2719231) || (lba>=3225088 && last<=BKY_UFS_LAST_LBA-34))))return -1;
    if (bky_ufs_probe_build(s->memory,s->dma,operation==2?BKY_UFS_SCRATCH_FLUSH:BKY_UFS_GPT,tag)) return -1;
    if(operation!=2){
        be32(s->memory+4096+18,(uint32_t)lba);
        s->memory[4096+23]=(uint8_t)(blocks>>8);s->memory[4096+24]=(uint8_t)blocks;
        be32(s->memory+4096+12,bytes);le32(s->memory+4096+140,bytes-1);
        s->memory[4096+17]=flags&8u;
    }
    if(operation==1){
        le32(s->memory,0x13000000u);s->memory[4096+1]=0x20;s->memory[4096+16]=0x2a;
        memcpy(s->memory+8192,data,bytes);
    }
    s->submitted=0;s->restored=0;s->response_valid=0;s->tag=tag;
    if (s->io.read(s->io.context,0)!=0x1187101f ||
        s->io.read(s->io.context,8)!=0x300 || s->io.read(s->io.context,0x34)!=1 ||
        (s->io.read(s->io.context,0x30)&15)!=15 || s->io.read(s->io.context,0x24) ||
        s->io.read(s->io.context,0x58) || s->io.read(s->io.context,0x78) ||
        s->io.read(s->io.context,0x80)) return -2;
    uint32_t expected_lo=s->owned?(uint32_t)s->dma:0x4afa1000;
    uint32_t expected_hi=s->owned?(uint32_t)(s->dma>>32):0;
    if(s->io.read(s->io.context,0x50)!=expected_lo ||
       s->io.read(s->io.context,0x54)!=expected_hi ||
       s->io.read(s->io.context,0x60)!=(s->owned?1u:0u))return -2;
    for (unsigned i=0;i<8;i++)
        if (s->io.read(s->io.context,0x2014+i*0x80) ||
            s->io.read(s->io.context,0x201c+i*0x80)) return -2;
    s->faulted=1;
    s->io.barrier(s->io.context);
    if(!s->owned){
        s->io.write(s->io.context,0x50,(uint32_t)s->dma);
        s->io.write(s->io.context,0x54,(uint32_t)(s->dma>>32));
        if (s->io.read(s->io.context,0x50)!=(uint32_t)s->dma ||
            s->io.read(s->io.context,0x54)!=(uint32_t)(s->dma>>32)) return -3;
        s->io.write(s->io.context,0x60,1);
        if (s->io.read(s->io.context,0x60)!=1) return -3;
        if(s->persistent)s->owned=1;
    }
    s->phase=1;s->submitted=1;
    s->io.write(s->io.context,0x58,1);
    return 0;
}
int bky_ufs_read_begin(struct bky_ufs_probe_state *s,uint64_t lba,uint8_t tag){return io_begin(s,lba,1,tag,NULL,0,0);}
int bky_ufs_write_begin(struct bky_ufs_probe_state *s,uint64_t lba,uint8_t tag,const uint8_t *data){return io_begin(s,lba,1,tag,data,1,0);}
int bky_ufs_read_blocks_begin(struct bky_ufs_probe_state *s,uint64_t lba,uint32_t blocks,uint8_t tag){return io_begin(s,lba,blocks,tag,NULL,0,0);}
int bky_ufs_read_blocks_flags_begin(struct bky_ufs_probe_state *s,uint64_t lba,uint32_t blocks,uint8_t tag,uint8_t flags){return io_begin(s,lba,blocks,tag,NULL,0,flags);}
int bky_ufs_write_blocks_begin(struct bky_ufs_probe_state *s,uint64_t lba,uint32_t blocks,uint8_t tag,const uint8_t *data){return io_begin(s,lba,blocks,tag,data,1,0);}
int bky_ufs_flush_begin(struct bky_ufs_probe_state *s,uint8_t tag){return io_begin(s,0,0,tag,NULL,2,0);}
int bky_ufs_enable_persistent(struct bky_ufs_probe_state *s){
    if(!s || s->faulted || s->phase || (s->submitted && !s->restored))return -1;
    s->persistent=1;return 0;
}
int bky_ufs_release(struct bky_ufs_probe_state *s){
    if(!s || s->faulted || s->phase)return -1;
    if(!s->owned)return 0;
    if(s->io.read(s->io.context,0x50)!=(uint32_t)s->dma ||
       s->io.read(s->io.context,0x54)!=(uint32_t)(s->dma>>32) ||
       s->io.read(s->io.context,0x60)!=1 || s->io.read(s->io.context,0x24) ||
       s->io.read(s->io.context,0x58) || s->io.read(s->io.context,0x78) ||
       s->io.read(s->io.context,0x80))return -2;
    s->faulted=1;
    s->io.write(s->io.context,0x60,0);
    if(s->io.read(s->io.context,0x60) || s->io.read(s->io.context,0x58))return -3;
    s->io.write(s->io.context,0x50,0x4afa1000);s->io.write(s->io.context,0x54,0);
    if(s->io.read(s->io.context,0x50)!=0x4afa1000 || s->io.read(s->io.context,0x54))return -3;
    s->owned=0;s->faulted=0;s->restored=1;return 0;
}
int bky_ufs_read_poll(struct bky_ufs_probe_state *s) {
    if (!s || !s->phase || !s->submitted) return -1;
    if (s->phase==1) {
        uint8_t *r=s->memory+4096+32;
        if (s->io.read(s->io.context,0x58)&1) return 1;
        s->io.barrier(s->io.context);
        s->ocs=getle32(s->memory+8)&255;
        s->response_valid=s->ocs==0 && r[0]==0x21 && r[1]==0 && r[2]==3 &&
            r[3]==s->tag && !r[6] && !r[7] && !r[8] && !r[10] && !r[11] &&
            !r[12] && !r[13] && !r[14] && !r[15] && !r[32] && !r[33];
        if(s->persistent && s->owned){
            if(s->io.read(s->io.context,0x60)!=1 ||
               s->io.read(s->io.context,0x50)!=(uint32_t)s->dma ||
               s->io.read(s->io.context,0x54)!=(uint32_t)(s->dma>>32))return -3;
            s->phase=0;s->restored=1;s->faulted=!s->response_valid;
            return s->response_valid?0:-5;
        }
        s->io.write(s->io.context,0x60,0);s->phase=2;
    }
    if (s->io.read(s->io.context,0x60)&1) return 1;
    if (s->io.read(s->io.context,0x58)) return -4;
    s->io.write(s->io.context,0x50,0x4afa1000);
    s->io.write(s->io.context,0x54,0);
    if (s->io.read(s->io.context,0x50)!=0x4afa1000 ||
        s->io.read(s->io.context,0x54) || s->io.read(s->io.context,0x60)) return -3;
    s->restored=1;s->phase=0;s->faulted=!s->response_valid;
    return s->response_valid?0:-5;
}
void bky_ufs_read_timeout(struct bky_ufs_probe_state *s) {
    /* Never stop/restore/reuse a list whose completion is unresolved. */
    s->faulted=1;s->phase=0;
}
