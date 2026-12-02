// SPDX-License-Identifier: GPL-2.0-only
/* Source-compatible Huawei shared mailbox envelope; no MMIO or shared-memory
 * access. Ring ownership and IPC notification belong to a platform bus owner. */
#include "hifi-mailbox.h"

static void put32(uint8_t *p, uint32_t x)
{
    p[0]=(uint8_t)x; p[1]=(uint8_t)(x>>8);
    p[2]=(uint8_t)(x>>16); p[3]=(uint8_t)(x>>24);
}

int bky_hifi_mailbox_encode(uint8_t *out, size_t capacity,
    uint32_t timestamp, uint32_t sequence, uint32_t mailcode,
    const uint8_t *payload, size_t payload_bytes, size_t *out_bytes)
{
    if (!out || !payload || !payload_bytes || !out_bytes ||
        mailcode != BKY_HIFI_AUDIO_MAILCODE ||
        payload_bytes > BKY_HIFI_MAIL_MAX_RECORD_BYTES-BKY_HIFI_MAIL_HEADER_BYTES)
        return 0;

    const size_t raw_bytes=BKY_HIFI_MAIL_HEADER_BYTES+payload_bytes;
    const size_t aligned_bytes=(raw_bytes+3u)&~(size_t)3u;
    if (aligned_bytes>capacity || aligned_bytes>BKY_HIFI_MAIL_MAX_RECORD_BYTES)
        return 0;

    uint8_t record[BKY_HIFI_MAIL_MAX_RECORD_BYTES]={0};
    put32(record+0,UINT32_C(0xA5A5A5A5)); /* partition */
    put32(record+4,timestamp);            /* write_slice */
    put32(record+8,0);                    /* read_slice */
    put32(record+12,sequence);
    put32(record+16,0);                   /* deprecated priority */
    put32(record+20,mailcode);
    put32(record+24,0);                   /* reserve[0] */
    put32(record+28,0);                   /* reserve[1] */
    put32(record+32,(uint32_t)payload_bytes);
    for (size_t i=0;i<payload_bytes;i++) record[BKY_HIFI_MAIL_HEADER_BYTES+i]=payload[i];
    for (size_t i=0;i<aligned_bytes;i++) out[i]=record[i];
    *out_bytes=aligned_bytes;
    return 1;
}
