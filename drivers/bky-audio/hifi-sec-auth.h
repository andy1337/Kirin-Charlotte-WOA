/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIFI_SEC_AUTH_H
#define BKY_HIFI_SEC_AUTH_H
#include <stddef.h>
#include <stdint.h>

#define BKY_AUTH_CERT_BYTES 0x2000u
#define BKY_AUTH_DATA_BYTES 0xa00000u
#define BKY_AUTH_CHUNK_BYTES 0x100000u
#define BKY_AUTH_RESULT_BYTES 320u
#define BKY_AUTH_NOT_SUPPORTED UINT32_C(0xffff000a)

enum bky_auth_command { BKY_AUTH_INIT=1,BKY_AUTH_CERT=2,BKY_AUTH_DATA=3,
    BKY_AUTH_VERIFY=4,BKY_AUTH_FINAL=5 };
enum bky_auth_status { BKY_AUTH_OK=0,BKY_AUTH_ARGUMENT,BKY_AUTH_BUSY,
    BKY_AUTH_NOT_READY,BKY_AUTH_IO_ERROR,BKY_AUTH_TEE_ERROR,BKY_AUTH_RESPONSE };
enum bky_auth_stage { BKY_AUTH_STAGE_NONE=0,BKY_AUTH_STAGE_CONTEXT,
    BKY_AUTH_STAGE_OPEN,BKY_AUTH_STAGE_INIT,BKY_AUTH_STAGE_CERT,
    BKY_AUTH_STAGE_DATA,BKY_AUTH_STAGE_VERIFY,BKY_AUTH_STAGE_FINAL,
    BKY_AUTH_STAGE_DONE };
enum bky_auth_state { BKY_AUTH_IDLE=0,BKY_AUTH_ACTIVE,BKY_AUTH_FAILED,
    BKY_AUTH_AUTHENTICATED };
struct bky_auth_uuid { uint32_t low;uint16_t mid,high;uint8_t node[8]; };
struct bky_auth_image_id { char partition[36];char image[36]; };
struct bky_auth_result { uint32_t code,origin; };
struct bky_auth_param {
    void *buffer;size_t bytes;uint32_t a,b;
};
/* GP in-process descriptor, NOT a hardware wire structure. No pointer here
 * may be cast to a physical address. The platform copies temp buffers into
 * its separately registered TEE communication pool. */
struct bky_auth_operation {
    uint32_t types,started,cancel;
    struct bky_auth_param p[4];
};
struct bky_auth_ops {
    void *context;
    int (*read)(void *,uint64_t offset,void *out,size_t count,size_t *actual);
    /* Each function must finish synchronously and release all borrowed
     * pointers before return, INCLUDING errors. Pending/RPC processing and
     * cancellation/quiescence belong to the platform; returning pending while
     * retaining this memory violates the API. No core-side blind retry. */
    struct bky_auth_result (*initialize)(void *);
    struct bky_auth_result (*open)(void *,const struct bky_auth_uuid *,
        uint32_t login,struct bky_auth_operation *);
    struct bky_auth_result (*invoke)(void *,enum bky_auth_command,
        struct bky_auth_operation *);
    void (*close)(void *);
    void (*finalize)(void *);
    /* Read-only owner validation before each operation. A caller setting
     * arbitrary booleans is not evidence. Real owner must establish identity,
     * current generation, trusted memory, RPC and reset lifetime. */
    int (*owner_current)(void *,uint64_t generation);
};
struct bky_auth_report {
    enum bky_auth_stage stage;
    struct bky_auth_result secure;
    uint32_t submitted_bytes,chunks;
    unsigned transaction_complete;
    /* Authentication success is NOT proof of DSP activity/readiness. */
    uint8_t metadata[BKY_AUTH_RESULT_BYTES];
};
struct bky_auth_loader { enum bky_auth_state state;struct bky_auth_report report; };
/* Init only fresh or externally quiesced storage, never inside a callback.
 * Caller externally serializes; ACTIVE rejects recursion, not parallel threads. */
void bky_sec_auth_init(struct bky_auth_loader *loader);
enum bky_auth_status bky_sec_auth_load(struct bky_auth_loader *loader,
    const struct bky_auth_ops *ops,uint64_t generation,uint64_t image_bytes,
    uint8_t *scratch,size_t scratch_bytes);
/* Validates ONLY the fixed per-command GP shape; does not authenticate an
 * image or prove that buffers belong to registered TEE memory. */
int bky_sec_auth_operation_valid(enum bky_auth_command command,
    const struct bky_auth_operation *operation);
#endif
