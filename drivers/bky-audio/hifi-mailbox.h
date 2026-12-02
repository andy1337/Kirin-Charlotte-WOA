/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIFI_MAILBOX_H
#define BKY_HIFI_MAILBOX_H

#include <stddef.h>
#include <stdint.h>

/* Source-derived ACPU -> HiFi audio mail-code. The queue/mailbox remains
 * owned by the platform transport; this routine only serializes one record. */
#define BKY_HIFI_AUDIO_MAILCODE UINT32_C(0x00040003)
#define BKY_HIFI_MAIL_HEADER_BYTES 36u
#define BKY_HIFI_MAIL_MAX_RECORD_BYTES 1536u

/* Encode Huawei drv_mailbox_cfg.h struct mb_mail followed by the PCM body.
 * out_bytes includes the 4-byte ring alignment padding. Payload length in the
 * 36-byte header excludes padding. No output is modified on failure. */
int bky_hifi_mailbox_encode(uint8_t *out, size_t capacity,
    uint32_t timestamp, uint32_t sequence, uint32_t mailcode,
    const uint8_t *payload, size_t payload_bytes, size_t *out_bytes);

#endif
