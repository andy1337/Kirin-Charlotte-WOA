/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ITRUSTEE_BOOTSTRAP_H
#define BKY_ITRUSTEE_BOOTSTRAP_H
#include "itrustee-queue.h"
#include "hifi-sec-auth-wire.h"
#define BKY_TEE_POOL_BYTES UINT32_C(0x400000)
#define BKY_TEE_REGISTER_MAILBOX UINT32_C(0x17)
#define BKY_TEE_REGISTER_NOTIFY UINT32_C(0x08)
#define BKY_TEE_REQUEST UINT32_C(0xb2000008)
/* Pure encoding of mailbox_register(). Both addresses must be actual owned,
 * stable physical memory with platform-approved cache attributes. The operation
 * buffer is allocated BEFORE registering the pool and is not a GP temp memref.
 * No allocation, mapping, registration, reset, FF-A or SMC occurs here. */
int bky_tee_encode_pool_registration(uint8_t command[BKY_TEE_COMMAND_BYTES],
    uint8_t operation[BKY_AUTH_OPERATION_WIRE_BYTES],
    uint64_t pool_physical,uint32_t pool_bytes,uint64_t operation_physical);
/* send_smc_cmd(TSP_REQUEST, command_page, SECURE_CONFIG, wait) per source.
 * Output is FF-A data0..4, NOT an immediately executable SMCCC argument block.
 * Register only after platform proves queue ownership and all former secure
 * users quiesced. A valid encoding is not evidence of registration permission. */
int bky_tee_encode_command_page_registration(uint32_t data[5],
    uint64_t page_physical);
/* Native send_notify_cmd(REGISTER_NOTIFY_MEMORY) descriptor. Operation is
 * inside the registered TEE pool. Notification page is independently owned,
 * stable 4KiB allocation, outside command/communication pool, pinned until
 * actual secure unregister/quiescence. No existing reserved region is used. */
int bky_tee_encode_notify_registration(uint8_t command[BKY_TEE_COMMAND_BYTES],
    uint8_t operation[BKY_AUTH_OPERATION_WIRE_BYTES],uint64_t notify_physical,
    struct bky_auth_pool_span pool,struct bky_auth_pool_span operation_span);
#endif
