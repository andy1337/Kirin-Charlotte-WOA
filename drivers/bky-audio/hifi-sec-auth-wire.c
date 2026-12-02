/* SPDX-License-Identifier: GPL-2.0-only */
#include "hifi-sec-auth-wire.h"
static void put(uint8_t *out,uint32_t n)
{
    out[0]=(uint8_t)n;out[1]=(uint8_t)(n>>8);
    out[2]=(uint8_t)(n>>16);out[3]=(uint8_t)(n>>24);
}
static int contains(struct bky_auth_pool_span pool,struct bky_auth_pool_span p,
    size_t required)
{
    if(!pool.physical || !pool.bytes || pool.physical>UINT64_MAX-pool.bytes ||
       !p.physical || p.physical<pool.physical || p.physical%4 ||
       required>p.bytes || p.physical>UINT64_MAX-p.bytes)return 0;
    return p.physical-pool.physical<=pool.bytes &&
        p.bytes<=pool.bytes-(p.physical-pool.physical);
}
int bky_sec_auth_encode_operation(uint8_t out[BKY_AUTH_OPERATION_WIRE_BYTES],
    enum bky_auth_command cmd,const struct bky_auth_operation *o,
    struct bky_auth_pool_span pool,const struct bky_auth_pool_span p[4])
{
    uint8_t wire[BKY_AUTH_OPERATION_WIRE_BYTES]={0};
    if(!out || !p || !bky_sec_auth_operation_valid(cmd,o))return 0;
    for(unsigned i=0;i<4;i++) {
        unsigned type=(o->types>>(4u*i))&15u;
        if(type==5 || type==7) {
            if(!contains(pool,p[i],o->p[i].bytes))return 0;
            for(unsigned j=0;j<i;j++) {
                unsigned previous=(o->types>>(4u*j))&15u;
                if((previous==5 || previous==7) &&
                   p[i].physical<p[j].physical+p[j].bytes &&
                   p[j].physical<p[i].physical+p[i].bytes)return 0;
            }
            put(wire+4+8*i,(uint32_t)p[i].physical);
            put(wire+8+8*i,(uint32_t)o->p[i].bytes);
            put(wire+36+4*i,(uint32_t)(p[i].physical>>32));
        } else {
            if(p[i].physical || p[i].bytes)return 0;
            if(type==1) {put(wire+4+8*i,o->p[i].a);put(wire+8+8*i,o->p[i].b);}
        }
    }
    put(wire,o->types);
    for(unsigned i=0;i<sizeof(wire);i++)out[i]=wire[i];
    return 1;
}
int bky_sec_auth_ffa_args(const uint64_t x[5],uint32_t data[5])
{
    if(!x || !data)return 0;
    for(unsigned i=0;i<5;i++)if(x[i]>UINT32_MAX)return 0;
    for(unsigned i=0;i<4;i++)data[i]=(uint32_t)x[i+1];
    data[4]=(uint32_t)x[0];return 1;
}
void bky_sec_auth_ffa_reply(const uint32_t data[5],uint32_t result[4])
{
    if(!data || !result)return;
    result[0]=data[4];result[1]=data[0];result[2]=data[1];result[3]=data[2];
}
