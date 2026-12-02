/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ITRUSTEE_GP_H
#define BKY_ITRUSTEE_GP_H
#include "hifi-sec-auth-wire.h"
#include "itrustee-queue.h"

enum bky_tee_gp_action { BKY_TEE_GP_OPEN=0,BKY_TEE_GP_INVOKE,BKY_TEE_GP_CLOSE };
/* Provider-owned context IDs, NOT caller-controlled authentication claims.
 * Transport must allocate a dev_file identity accepted by iTrustee, establish
 * a real authorized kernel principal and serialize the session. Numeric UID=0
 * in a test descriptor is NOT proof of a legitimate Windows identity. */
struct bky_tee_gp_identity {
    uint32_t device,session,uid,thread,process,origin;
};
struct bky_tee_gp_result { uint32_t code,origin,session,agent; };
/* LOGIN_IDENTIFY's fixed root-id and package parameters in registered pool.
 * Writes descriptors only; provider must copy uint32 zero and "sec_auth\0"
 * (9 bytes) to the exact spans and keep them pinned through terminal response.
 * No arbitrary login, UUID, package or memref is exposed. */
int bky_tee_gp_open_operation(uint8_t out[BKY_AUTH_OPERATION_WIRE_BYTES],
    struct bky_auth_pool_span pool,struct bky_auth_pool_span root_id,
    struct bky_auth_pool_span package);
/* Build packed 89-byte init_smc_cmd equivalent for fixed sec_auth only.
 * Open uses global command2, close global command3, invoke TA command1..5.
 * For open/invoke operation must be inside the registered pool. close has no
 * operation. These fields alone do not build/submit a session or load a TA. */
int bky_tee_gp_command(uint8_t out[BKY_TEE_COMMAND_BYTES],enum bky_tee_gp_action,
    unsigned auth_command,const struct bky_tee_gp_identity *,
    struct bky_auth_pool_span pool,struct bky_auth_pool_span operation);
/* Validate response identity against submitted descriptor and queue event.
 * Pending/Pending2 returns raw result; caller MUST retain all pool leases and
 * let the real platform handle agent/RPC. Success is not DSP-ready evidence. */
int bky_tee_gp_response(const uint8_t sent[BKY_TEE_COMMAND_BYTES],
    const uint8_t received[BKY_TEE_COMMAND_BYTES],uint32_t event,
    struct bky_tee_gp_result *result);
#endif
