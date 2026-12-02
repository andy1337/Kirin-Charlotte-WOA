/* SPDX-License-Identifier: GPL-2.0-only */
#include "itrustee-platform.h"
static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0]|((uint16_t)p[1]<<8));
}
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
int bky_tee_check_compatibility(const uint8_t *data,size_t bytes,
    struct bky_tee_compatibility *result)
{
    if(!data || !result || bytes!=12 || get32(data)!=UINT32_C(0x5a5a5a5a) ||
       get32(data+4)!=2)return 0;
    *result=(struct bky_tee_compatibility){get32(data+4),get32(data+8),get32(data+8)!=0};
    return 1;
}
int bky_tee_find_partition(const uint8_t *data,size_t bytes,size_t count,
    uint16_t source,uint64_t generation,struct bky_tee_ffa_identity *result)
{
    static const uint8_t uuid[16]={0x48,0x61,0x78,0xe0,0xe7,0xf8,0x11,0xe3,
        0xbc,0x5e,0,2,0xa5,0xd5,0xc5,0x1b};
    struct bky_tee_ffa_identity found={0};unsigned matches=0;
    if(!data || !result || !count || count>4096u/24u ||
       count>bytes/24u || source>=0x8000 || !generation)return 0;
    for(size_t i=0;i<count;i++) {
        const uint8_t *entry=data+i*24;unsigned equal=1;
        for(unsigned j=0;j<16;j++)if(entry[8+j]!=uuid[j])equal=0;
        if(!equal)continue;
        uint16_t endpoint=get16(entry),contexts=get16(entry+2);
        if(endpoint<0x8000 || endpoint==0xffff || endpoint==source || !contexts ||
           !(get32(entry+4)&1u) || ++matches>1)return 0;
        found.source=source;found.destination=endpoint;found.generation=generation;
        for(unsigned j=0;j<16;j++)found.partition_uuid[j]=uuid[j];
    }
    if(matches!=1)return 0;
    *result=found;return 1;
}
