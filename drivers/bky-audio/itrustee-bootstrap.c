/* SPDX-License-Identifier: GPL-2.0-only */
#include "itrustee-bootstrap.h"
static void put(uint8_t *p,uint32_t v)
{
    p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);
    p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);
}
int bky_tee_encode_pool_registration(uint8_t command[BKY_TEE_COMMAND_BYTES],
    uint8_t operation[BKY_AUTH_OPERATION_WIRE_BYTES],uint64_t pool,
    uint32_t bytes,uint64_t op)
{
    uint8_t cmd[BKY_TEE_COMMAND_BYTES]={0};
    uint8_t args[BKY_AUTH_OPERATION_WIRE_BYTES]={0};
    if(!command || !operation || !pool || pool%4096 ||
       bytes!=BKY_TEE_POOL_BYTES || pool>UINT64_MAX-bytes ||
       !op || op%4 || op>UINT64_MAX-BKY_AUTH_OPERATION_WIRE_BYTES)
        return 0;
    /* Mirror separate kzalloc operation used by vendor's mailbox_register;
     * do not let the pre-registration operation alias the pool being registered. */
    if(op<pool+bytes && pool<op+BKY_AUTH_OPERATION_WIRE_BYTES)return 0;
    put(args,0x11); /* VALUE_INPUT, VALUE_INPUT, NONE, NONE */
    put(args+4,(uint32_t)pool);put(args+8,(uint32_t)(pool>>32));
    put(args+12,bytes);
    /* cmd_type GLOBAL=0, cmd_id REGISTER_MAILBOX; remaining fields zero. */
    put(cmd+20,BKY_TEE_REGISTER_MAILBOX);
    put(cmd+36,(uint32_t)op);put(cmd+40,(uint32_t)(op>>32));
    for(unsigned i=0;i<sizeof(cmd);i++)command[i]=cmd[i];
    for(unsigned i=0;i<sizeof(args);i++)operation[i]=args[i];
    return 1;
}
int bky_tee_encode_notify_registration(uint8_t command[BKY_TEE_COMMAND_BYTES],
    uint8_t operation[BKY_AUTH_OPERATION_WIRE_BYTES],uint64_t notify,
    struct bky_auth_pool_span pool,struct bky_auth_pool_span op)
{
    uint8_t cmd[BKY_TEE_COMMAND_BYTES]={0};
    uint8_t args[BKY_AUTH_OPERATION_WIRE_BYTES]={0};
    if(!command || !operation || !notify || notify%4096 ||
       notify>UINT64_MAX-4096 || !pool.physical ||
       pool.bytes!=BKY_TEE_POOL_BYTES || pool.physical>UINT64_MAX-pool.bytes ||
       op.physical<pool.physical || op.physical%4 ||
       op.bytes<BKY_AUTH_OPERATION_WIRE_BYTES ||
       op.physical>UINT64_MAX-op.bytes)return 0;
    uint64_t offset=op.physical-pool.physical;
    if(offset>pool.bytes || op.bytes>pool.bytes-offset ||
       (notify<pool.physical+pool.bytes && pool.physical<notify+4096))return 0;
    put(args,0x11);put(args+4,(uint32_t)notify);
    put(args+8,(uint32_t)(notify>>32));put(args+12,4096);
    put(cmd+20,BKY_TEE_REGISTER_NOTIFY);put(cmd+36,(uint32_t)op.physical);
    put(cmd+40,(uint32_t)(op.physical>>32));
    for(unsigned i=0;i<sizeof(cmd);i++)command[i]=cmd[i];
    for(unsigned i=0;i<sizeof(args);i++)operation[i]=args[i];
    return 1;
}
int bky_tee_encode_command_page_registration(uint32_t data[5],uint64_t page)
{
    if(!data || !page || page%4096 || page>UINT64_MAX-BKY_TEE_QUEUE_PAGE_BYTES)
        return 0;
    /* Vendor x1 is unsigned long cmd_addr but active FF-A uses AArch32;
     * explicitly split low/high as send_smc_cmd() intends. */
    uint64_t x[5]={BKY_TEE_REQUEST,(uint32_t)page,0xf,(uint32_t)(page>>32),0};
    return bky_sec_auth_ffa_args(x,data);
}
