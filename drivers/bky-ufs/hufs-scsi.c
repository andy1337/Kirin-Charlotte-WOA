/* SPDX-License-Identifier: MIT */
#include "hufs-scsi.h"
#include <string.h>
static uint64_t be(const uint8_t *d,unsigned n) {
    uint64_t v=0;while(n--)v=(v<<8)|*d++;return v;
}
static void put(uint8_t *d,unsigned n,uint64_t v) {
    while(n){d[--n]=(uint8_t)v;v>>=8;}
}
static void sense(struct bky_scsi_plan *p,uint8_t key,uint8_t asc) {
    p->kind=BKY_SCSI_SENSE;p->key=key;p->asc=asc;p->length=0;
}
static void clip(struct bky_scsi_plan *p,uint32_t alloc,uint32_t bytes) {
    if(p->length>alloc)p->length=alloc;
    if(p->length>bytes)p->length=bytes;
}
void bky_scsi_plan(const uint8_t *c,size_t n,uint32_t bytes,struct bky_scsi_plan *p) {
    uint32_t alloc=0,blocks;
    memset(p,0,sizeof(*p));p->kind=BKY_SCSI_REPLY;
    if(!c || n<6 || n>16){sense(p,5,0x24);return;}
    switch(c[0]) {
    case 0x00: /* TEST UNIT READY, readiness established by hardware probe. */
        return;
    case 0x03: /* Autosense is delivered with each CHECK CONDITION. */
        if(c[1]){sense(p,5,0x24);return;}
        p->reply[0]=0x70;p->reply[7]=10;p->length=18;alloc=c[4];break;
    case 0x12: /* Identity of this read-only adapter presentation, not a
                 claim to provide the manufacturer's serial/WWN. */
        if(c[1]&0xfe){sense(p,5,0x24);return;}
        if(c[1]&1) {
            if(c[2]){sense(p,5,0x24);return;}
            p->reply[3]=1;p->reply[4]=0;p->length=5;
        } else {
            if(c[2]){sense(p,5,0x24);return;}
            /* The Windows LUN is intentionally queue-depth one; do not claim
               tagged command queuing in standard INQUIRY. */
            p->reply[2]=5;p->reply[3]=2;p->reply[4]=31;p->reply[7]=0;
            memcpy(p->reply+8,"BKY WOA ",8);
            memcpy(p->reply+16,"HUFS LUN3 RO    ",16);
            memcpy(p->reply+32,"0073",4);p->length=36;
        }
        alloc=(uint32_t)be(c+3,2);break;
    case 0x25:
        if(n<10 || c[1] || be(c+2,4) || c[6] || c[7] || c[8]){sense(p,5,0x24);return;}
        put(p->reply,4,BKY_UFS_LAST_LBA);put(p->reply+4,4,4096);
        p->length=8;alloc=8;break;
    case 0x9e:
        if(n!=16 || c[1]!=0x10 || be(c+2,8) || c[14]){sense(p,5,0x24);return;}
        put(p->reply,8,BKY_UFS_LAST_LBA);put(p->reply+8,4,4096);
        p->length=32;alloc=(uint32_t)be(c+10,4);break;
    case 0xa0:
        if(n<12 || c[2]){sense(p,5,0x24);return;}
        p->reply[3]=8;p->length=16;alloc=(uint32_t)be(c+6,4);break;
    case 0x1a:case 0x5a: {
        unsigned header=c[0]==0x1a?4:8,page=c[2]&0x3f,pc=c[2]>>6;
        if((c[0]==0x5a && n<10) || (c[1]&~8u) || c[3] || pc==3 ||
           (page!=0 && page!=8 && page!=0x1c && page!=0x3f)){sense(p,5,0x24);return;}
        p->reply[header==4?2:3]=0x80; /* write protected, no DPO/FUA */
        p->length=header;
        if(page==8 || page==0x3f) {
            p->reply[p->length]=8;p->reply[p->length+1]=18;p->length+=20;
        }
        if(page==0x1c || page==0x3f) {
            p->reply[p->length]=0x1c;p->reply[p->length+1]=10;p->length+=12;
        }
        if(header==4){p->reply[0]=(uint8_t)(p->length-1);alloc=c[4];}
        else {put(p->reply,2,p->length-2);alloc=(uint32_t)be(c+7,2);}
        break;
    }
    case 0x28:case 0x88:
        if((c[0]==0x28 && n<10) || (c[0]==0x88 && n!=16) ||
           (c[1]&~0x18u) || (c[0]==0x28?c[6]:c[14])){sense(p,5,0x24);return;}
        p->lba=be(c+2,c[0]==0x28?4:8);
        blocks=(uint32_t)be(c+(c[0]==0x28?7:10),c[0]==0x28?2:4);
        if(!blocks)return;
        if(p->lba>BKY_UFS_LAST_LBA || (uint64_t)blocks-1>BKY_UFS_LAST_LBA-p->lba){sense(p,5,0x21);return;}
        if(blocks>BKY_UFS_MAX_BLOCKS || bytes!=blocks*BKY_UFS_BLOCK_BYTES){sense(p,5,0x24);return;}
        p->kind=BKY_SCSI_READ;p->length=bytes;p->fua=(c[1]&8)!=0;return;
    case 0x35:case 0x91: /* No write cache exists in this presentation. */
        if(n<(c[0]==0x35?10u:16u) || c[1]){sense(p,5,0x24);return;}
        return;
    case 0x1e: /* fixed media; no lock/eject side effect */
        return;
    case 0x1b:
        if(c[1] || c[4]!=1){sense(p,5,0x24);return;}
        return;
    case 0x0a:case 0x2a:case 0xaa:case 0x8a:case 0x15:case 0x55:
    case 0x04:case 0x42:case 0x41:case 0x93:case 0xb5:
        sense(p,7,0x27);return;
    default:sense(p,5,0x20);return;
    }
    clip(p,alloc,bytes);
}
void bky_scsi_plan_policy(const uint8_t *c,size_t n,uint32_t bytes,const uint8_t *policy,struct bky_scsi_plan *p) {
    if(!policy || !c || n<6 || n>16){memset(p,0,sizeof(*p));sense(p,5,0x24);return;}
    if(c[0]==0x2a || c[0]==0x8a){
        memset(p,0,sizeof(*p));
        if(n!=(c[0]==0x2a?10u:16u) || (c[1]&~0x18u) || (c[0]==0x2a?c[6]:c[14])){sense(p,5,0x24);return;}
        p->lba=be(c+2,c[0]==0x2a?4:8);
        uint32_t blocks=(uint32_t)be(c+(c[0]==0x2a?7:10),c[0]==0x2a?2:4);
        if(!blocks){p->kind=BKY_SCSI_REPLY;return;}
        if(blocks>BKY_UFS_MAX_BLOCKS || bytes!=blocks*BKY_UFS_BLOCK_BYTES){sense(p,5,0x24);return;}
        if(!bky_policy_writable(policy,p->lba,blocks)){sense(p,7,0x27);return;}
        p->kind=BKY_SCSI_WRITE;p->length=bytes;p->fua=(c[1]&8)!=0;return;
    }
    bky_scsi_plan(c,n,bytes,p);
    if(c[0]==0x35 || c[0]==0x91){if(p->kind!=BKY_SCSI_SENSE)p->kind=BKY_SCSI_FLUSH;return;}
    if(c[0]==0x12 && !(c[1]&1) && p->kind!=BKY_SCSI_SENSE){
        memcpy(p->reply+8,policy+80,8);memcpy(p->reply+16,policy+88,16);memcpy(p->reply+32,policy+104,4);
    } else if(c[0]==0x12 && c[1]==1){
        uint32_t sn=bky_policy_get32(policy+108),alloc=(uint32_t)be(c+3,2);
        if(sn>63){sense(p,5,0x24);return;}
        memset(p,0,sizeof(*p));p->kind=BKY_SCSI_REPLY;p->reply[1]=c[2];
        if(c[2]==0){p->reply[3]=3;p->reply[4]=0;p->reply[5]=0x80;p->reply[6]=0x83;p->length=7;}
        else if(c[2]==0x80){p->reply[3]=(uint8_t)sn;memcpy(p->reply+4,policy+112,sn);p->length=4+sn;}
        else if(c[2]==0x83){
            /* T10 vendor ASCII designator; not a fabricated NAA/WWN. */
            p->reply[3]=(uint8_t)(4+24+sn);p->reply[4]=2;p->reply[5]=1;p->reply[7]=(uint8_t)(24+sn);
            memcpy(p->reply+8,policy+80,8);memcpy(p->reply+16,policy+88,16);memcpy(p->reply+32,policy+112,sn);p->length=32+sn;
        } else {sense(p,5,0x24);return;}
        clip(p,alloc,bytes);
    } else if((c[0]==0x1a || c[0]==0x5a) && p->kind!=BKY_SCSI_SENSE && bky_policy_get32(policy+52)){
        unsigned header=c[0]==0x1a?4:8;
        /* FUA is implemented with an ordered cache flush before completion. */
        p->reply[header==4?2:3]=0x10;
        if((c[2]&0x3f)==8 || (c[2]&0x3f)==0x3f)if((c[2]>>6)!=1)p->reply[header+2]|=4;
    }
}
