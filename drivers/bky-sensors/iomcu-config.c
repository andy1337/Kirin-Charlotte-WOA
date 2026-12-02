// SPDX-License-Identifier: GPL-2.0-only
/* Huawei iomcu_config.c native allocation order, zero initial state, INFO
 * logging and boot timestamp. Layout constants generated from actual header. */
#include "iomcu-config.h"
#include "iomcu-layout.h"
static const uint8_t order[]={0,1,2,3,7,6,4,5,9,10,11,12,13,8,14,15};
static uint32_t get32(const uint8_t*p)
{return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void put32(uint8_t*p,uint32_t v)
{for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static void put64(uint8_t*p,uint64_t v)
{put32(p,(uint32_t)v);put32(p+4,(uint32_t)(v>>32));}
int bky_iomcu_config_node(const uint8_t *p,size_t n,unsigned id,size_t expected,size_t *out)
{
    if(!p || !out || n!=4096 || id>=16 || expected!=bky_iomcu_config_sizes[id] ||
       get32(p+BKY_IOMCU_MAGIC_OFFSET)!=0xabcd1243 || get32(p+BKY_IOMCU_MAGIC_OFFSET+4))return 0;
    uint32_t used=BKY_IOMCU_HEADER_BYTES;
    for(unsigned i=0;i<16;i++) {
        unsigned node=order[i];uint32_t offset=get32(p+node*16+4),len=get32(p+node*16+8);
        if(offset!=used || len!=bky_iomcu_config_sizes[node] || len>=3072-used)return 0;
        used+=(len+3U)&~3U;
    }
    if(get32(p+BKY_IOMCU_USED_OFFSET)!=used)return 0;
    *out=get32(p+id*16+4);return 1;
}
int bky_iomcu_config_build(uint8_t *out,size_t n,uint64_t counter,uint64_t ns)
{
    if(!out || n!=4096)return 0;
    for(size_t i=0;i<n;i++)out[i]=0;
    uint32_t used=BKY_IOMCU_HEADER_BYTES;
    put64(out+BKY_IOMCU_MAGIC_OFFSET,0xabcd1243);
    for(unsigned i=0;i<16;i++) {
        unsigned id=order[i],len=bky_iomcu_config_sizes[id];
        put32(out+id*16+4,used);put32(out+id*16+8,len);used+=(len+3U)&~3U;
    }
    put32(out+BKY_IOMCU_USED_OFFSET,used);
    uint32_t log=get32(out+1*16+4),time=get32(out+5*16+4);
    put32(out+log+BKY_IOMCU_LOG_LEVEL_OFFSET,3);
    put64(out+time+BKY_IOMCU_TIME_BASE_OFFSET,counter);
    put64(out+time+BKY_IOMCU_TIME_BASE_OFFSET+8,ns);
    return 1;
}
int bky_iomcu_config_put(uint8_t *copy,size_t n,unsigned id,const void *data,size_t bytes)
{
    size_t offset;
    if(!data || !bky_iomcu_config_node(copy,n,id,bytes,&offset))return 0;
    const uint8_t *from=data;
    /* Support overlapping caller-owned buffers with memmove semantics. */
    if((uintptr_t)(copy+offset)>(uintptr_t)from) {
        for(size_t i=bytes;i>0;i--)copy[offset+i-1]=from[i-1];
    } else for(size_t i=0;i<bytes;i++)copy[offset+i]=from[i];
    return 1;
}
