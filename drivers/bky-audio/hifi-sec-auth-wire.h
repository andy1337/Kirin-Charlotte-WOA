/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIFI_SEC_AUTH_WIRE_H
#define BKY_HIFI_SEC_AUTH_WIRE_H
#include "hifi-sec-auth.h"
#define BKY_AUTH_OPERATION_WIRE_BYTES 52u
/* These are registered TEE communication-pool spans, NOT the audio DDR ring
 * or user/host pointers. Establish authentication, ownership, coherent mapping,
 * registration and generation before allocating these spans. */
struct bky_auth_pool_span { uint64_t physical;uint32_t bytes; };
int bky_sec_auth_encode_operation(uint8_t out[BKY_AUTH_OPERATION_WIRE_BYTES],
    enum bky_auth_command command,const struct bky_auth_operation *operation,
    struct bky_auth_pool_span pool,const struct bky_auth_pool_span params[4]);
/* Pure parameter remapping from active vendor ffa_abi.c. x0..x4 must already
 * be supplied by the platform command-queue owner. No secure call is issued.
 * Reject truncation rather than silently passing >32-bit FF-A arguments. */
int bky_sec_auth_ffa_args(const uint64_t x[5],uint32_t data[5]);
void bky_sec_auth_ffa_reply(const uint32_t data[5],uint32_t result[4]);
#endif
