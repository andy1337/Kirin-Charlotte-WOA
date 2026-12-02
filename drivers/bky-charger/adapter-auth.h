/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ADAPTER_AUTH_H
#define BKY_ADAPTER_AUTH_H
#include <stddef.h>
#include <stdint.h>

/* SCP and UFCS use the same 33-byte verification transcript in the supplied
 * factory bms_auth: random1[8], random2[8], received_digest[16], key_index.
 * Verification hashes random1 || provisioned_key[32] || random2 with SHA256
 * and compares its first16 bytes. No key, permissive default or Android ELF
 * is embedded here. Key material must come from the owner's factory package;
 * this board selects index2; index3 is the factory's other supported bank.
 * Index1's factory zero-key shortcut is deliberately unavailable. */
struct bky_adapter_auth_io {
    void *context;
    int (*key)(void *,unsigned index,uint8_t out[32]);
    int (*sha256)(void *,const uint8_t *,size_t,uint8_t out[32]);
};
enum bky_adapter_auth_result {
    BKY_AUTH_OK,BKY_AUTH_ARGUMENT,BKY_AUTH_UNAVAILABLE,
    BKY_AUTH_CRYPTO,BKY_AUTH_MISMATCH
};
enum bky_adapter_auth_result bky_adapter_auth_verify(
    const struct bky_adapter_auth_io *,const uint8_t *,size_t);
/* Fits adapter-fcp-scp and ufcs-adapter verify() callbacks. Context points
 * to bky_adapter_auth_io. Returns positive only for an actual digest match.
 * Platform serializes provisioning/teardown with complete auth exchanges. */
int bky_adapter_auth_callback(void *,const uint8_t *,size_t);
#endif
