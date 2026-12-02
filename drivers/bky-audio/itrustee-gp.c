/* SPDX-License-Identifier: GPL-2.0-only */
#include "itrustee-gp.h"
static const uint8_t uuid[16]={0xa1,0x54,0x4a,0x2f,0x3d,0x2b,0xc7,0x4e,
    0x91,0x4e,0xc4,0xf7,0x70,0x90,0x5f,0x7a};
static void put(uint8_t *p,uint32_t v)
{
    p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);
}
static uint32_t get(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static int in_pool(struct bky_auth_pool_span pool,struct bky_auth_pool_span p,
    uint32_t minimum)
{
    if(!pool.physical || !pool.bytes || pool.physical>UINT64_MAX-pool.bytes ||
       !p.physical || p.physical%4 || p.physical<pool.physical || p.bytes<minimum ||
       p.physical>UINT64_MAX-p.bytes)return 0;
    uint64_t off=p.physical-pool.physical;
    return off<=pool.bytes && p.bytes<=pool.bytes-off;
}
int bky_tee_gp_open_operation(uint8_t out[BKY_AUTH_OPERATION_WIRE_BYTES],
    struct bky_auth_pool_span pool,struct bky_auth_pool_span root,
    struct bky_auth_pool_span package)
{
    uint8_t op[BKY_AUTH_OPERATION_WIRE_BYTES]={0};
    if(!out || !in_pool(pool,root,4) || !in_pool(pool,package,9) ||
       (root.physical<package.physical+package.bytes &&
        package.physical<root.physical+root.bytes))return 0;
    put(op,0x5500);put(op+20,(uint32_t)root.physical);put(op+24,4);
    put(op+28,(uint32_t)package.physical);put(op+32,9);
    put(op+44,(uint32_t)(root.physical>>32));
    put(op+48,(uint32_t)(package.physical>>32));
    for(unsigned i=0;i<sizeof(op);i++)out[i]=op[i];
    return 1;
}
int bky_tee_gp_command(uint8_t out[BKY_TEE_COMMAND_BYTES],
    enum bky_tee_gp_action action,unsigned command,
    const struct bky_tee_gp_identity *id,struct bky_auth_pool_span pool,
    struct bky_auth_pool_span operation)
{
    uint8_t cmd[BKY_TEE_COMMAND_BYTES]={0};
    uint32_t type,code;
    if(!out || !id || !id->device || !id->thread || !id->process)return 0;
    if(action==BKY_TEE_GP_OPEN) {
        if(command || id->session || !in_pool(pool,operation,52))return 0;
        type=0;code=2;
    } else if(action==BKY_TEE_GP_CLOSE) {
        if(command || !id->session || operation.physical || operation.bytes)return 0;
        type=0;code=3;
    } else if(action==BKY_TEE_GP_INVOKE) {
        if(command<1 || command>5 || !id->session || !in_pool(pool,operation,52))return 0;
        type=1;code=command;
    } else return 0;
    for(unsigned i=0;i<sizeof(uuid);i++)cmd[i]=uuid[i];
    put(cmd+16,type);put(cmd+20,code);put(cmd+24,id->device);put(cmd+28,id->session);
    put(cmd+36,(uint32_t)operation.physical);put(cmd+40,(uint32_t)(operation.physical>>32));
    /* gp_ops.c converts kernel_api caller's LOGIN_IDENTIFY to this value. */
    put(cmd+44,UINT32_C(0x80000001));
    put(cmd+60,id->origin);put(cmd+72,id->uid);put(cmd+76,id->thread);put(cmd+80,id->process);
    /* teek_open_session/teek_invoke_command set cli_context.started from
     * operation.cancel_flag, NOT operation.started. Native sec_auth uses
     * started=1 but cancel_flag=0, so the packed command carries zero. */
    cmd[88]=0;
    for(unsigned i=0;i<sizeof(cmd);i++)out[i]=cmd[i];
    return 1;
}
int bky_tee_gp_response(const uint8_t sent[BKY_TEE_COMMAND_BYTES],
    const uint8_t received[BKY_TEE_COMMAND_BYTES],uint32_t event,
    struct bky_tee_gp_result *result)
{
    if(!sent || !received || !result || event>=BKY_TEE_SLOTS ||
       get(received+BKY_TEE_COMMAND_EVENT)!=event)return 0;
    for(unsigned i=0;i<16;i++)if(sent[i]!=uuid[i] || received[i]!=uuid[i])return 0;
    /* Session may be assigned by OPEN. Every other request remains in the
     * submitted session; return codes and agent IDs are secure outputs. */
    if(get(sent+16)!=get(received+16) || get(sent+20)!=get(received+20) ||
       get(sent+24)!=get(received+24))return 0;
    unsigned open=get(sent+16)==0 && get(sent+20)==2;
    if(!open && get(sent+28)!=get(received+28))return 0;
    uint32_t code=get(received+64);
    if(open && !code && !get(received+28))return 0;
    *result=(struct bky_tee_gp_result){code,get(received+60),get(received+28),get(received+32)};
    return 1;
}
