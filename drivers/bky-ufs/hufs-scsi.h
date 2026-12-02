/* SPDX-License-Identifier: MIT */
#ifndef BKY_HUFS_SCSI_H
#define BKY_HUFS_SCSI_H
#include <stdint.h>
#include <stddef.h>
#include "hufs-probe.h"
#include "hufs-policy.h"
enum bky_scsi_kind { BKY_SCSI_REPLY, BKY_SCSI_READ, BKY_SCSI_SENSE, BKY_SCSI_WRITE, BKY_SCSI_FLUSH };
struct bky_scsi_plan {
    enum bky_scsi_kind kind;
    uint32_t length;
    uint64_t lba;
    uint8_t key,asc,ascq;
    uint8_t fua;
    uint8_t reply[256];
};
/* Local read-only translation, not arbitrary CDB pass-through. Caller validates
   SRB direction/address and readiness. Transfers are 4KiB-aligned, <=128KiB. */
void bky_scsi_plan(const uint8_t *cdb,size_t cdb_length,uint32_t buffer_bytes,
                   struct bky_scsi_plan *out);
void bky_scsi_plan_policy(const uint8_t *,size_t,uint32_t,const uint8_t *policy,
                         struct bky_scsi_plan *out);
#endif
