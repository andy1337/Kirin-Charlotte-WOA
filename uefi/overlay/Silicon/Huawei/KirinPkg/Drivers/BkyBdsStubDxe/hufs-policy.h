/* SPDX-License-Identifier: MIT
 * Boot-frozen partition policy and GPT view. Byte offsets keep the firmware,
 * host preparation tool and Windows miniport independent of compiler ABI.
 */
#ifndef BKY_HUFS_POLICY_H
#define BKY_HUFS_POLICY_H
typedef unsigned char bky_u8;
typedef unsigned int bky_u32;
typedef unsigned long long bky_u64;
#define BKY_POLICY_CONFIG_BYTES 4096u
#define BKY_POLICY_BYTES 49152u
#define BKY_POLICY_PRIMARY 4096u
#define BKY_POLICY_BACKUP 28672u
#define BKY_POLICY_LAST 125014015ULL
#define BKY_POLICY_RANGES 256u
#define BKY_POLICY_MAX_RANGES 32u
#define BKY_POLICY_RANGE_BYTES 40u
/* Offsets: magic36, version40, bytes44, flags48, count52, last56,
   disk GUID64, vendor80, model88, revision104, SN length108, SN112,
   raw header/entry CRC176/180, config CRC188, ranges256. */
bky_u32 bky_policy_get32(const bky_u8 *);
bky_u64 bky_policy_get64(const bky_u8 *);
void bky_policy_put32(bky_u8 *,bky_u32);
void bky_policy_put64(bky_u8 *,bky_u64);
bky_u32 bky_policy_crc(const bky_u8 *,bky_u32);
bky_u32 bky_policy_header_crc(const bky_u8 *);
int bky_policy_prepare(bky_u8 *table,const bky_u8 *config,const bky_u8 *primary);
int bky_policy_validate(const bky_u8 *table);
int bky_policy_read(const bky_u8 *table,bky_u64 lba,bky_u8 *block);
int bky_policy_writable(const bky_u8 *table,bky_u64 lba,bky_u32 blocks);
#endif
