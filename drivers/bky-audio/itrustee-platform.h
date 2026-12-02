/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ITRUSTEE_PLATFORM_H
#define BKY_ITRUSTEE_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
#include "itrustee-ffa.h"

/* Snapshot validators, not a producer of trusted ownership. Read bytes only
 * after platform discovery/registration has established an authorized conduit,
 * generation and coherent mappings. Success here does not authorize an SMC. */
struct bky_tee_compatibility { uint32_t major,minor;unsigned minor_mismatch; };
int bky_tee_check_compatibility(const uint8_t *snapshot,size_t bytes,
    struct bky_tee_compatibility *result);
/* Vendor FF-A partition_info is24 bytes (id/context/properties/raw UUID).
 * This is NOT the standard FF-A1.0 8-byte descriptor. Callers must supply
 * the exact vendor source layout, never silently reinterpret other versions.
 * Match exactly one iTrustee identity with DIRECT_RECV and nonzero contexts;
 * reject duplicate matches, source alias or out-of-bound counts.
 * Endpoint discovery + UUID matching does NOT prove security ownership. */
int bky_tee_find_partition(const uint8_t *snapshot,size_t bytes,size_t count,
    uint16_t source,uint64_t generation,struct bky_tee_ffa_identity *result);
#endif
