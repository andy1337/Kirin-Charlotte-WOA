// SPDX-License-Identifier: GPL-2.0-only
/* Derived protocol layout: Huawei iomcu_link_ipc.c, iomcu_link_ipc_shm.c,
 * iomcu_tcp_amsm.c, and base/ap/30/protocol_{base,ext,platform}.h (2021-2022).
 * Pure parsing: no mailbox/MMIO access or acknowledgement. */
#include "iomcu-v5.h"
static uint16_t le16(const uint8_t *p) {return (uint16_t)(p[0]|((uint16_t)p[1]<<8));}
static uint32_t le32(const uint8_t *p) {return (uint32_t)le16(p)|((uint32_t)le16(p+2)<<16);}
static uint64_t le64(const uint8_t *p) {return le32(p)|((uint64_t)le32(p+4)<<32);}
enum bky_iomcu_result bky_iomcu_v5_message(const uint8_t *p,size_t n,
    const uint8_t *shared,size_t shared_n,struct bky_iomcu_message *out)
{
    struct bky_iomcu_message m={0};
    uint32_t offset,allocated;
    if(!p || !out)return BKY_IOMCU_ARGUMENT;
    if(n<4 || n>32 || n%4)return BKY_IOMCU_LENGTH;
    m.priority=p[0]&3;m.response=(p[0]>>2)&1;
    m.shared=(p[0]>>3)&1;m.version=p[0]>>4;m.transaction=p[1];m.tcp_bytes=le16(p+2);
    if(m.version>=3)return BKY_IOMCU_PROTOCOL;
    if(m.tcp_bytes<8)return BKY_IOMCU_LENGTH;
    if(!m.shared) {
        if(m.tcp_bytes>n-4)return BKY_IOMCU_LENGTH;
        m.tcp=p+4;
    } else {
        if(n<12)return BKY_IOMCU_LENGTH;
        if(!shared)return BKY_IOMCU_ARGUMENT;
        offset=le32(p+8);
        if(offset>shared_n || shared_n-offset<20)return BKY_IOMCU_LENGTH;
        const uint8_t *h=shared+offset;
        allocated=le32(h);
        if(allocated>shared_n-offset-20 || m.tcp_bytes>allocated)return BKY_IOMCU_LENGTH;
        if(le32(h+4)!=offset || le32(h+8)!=0x1a2b3c4dU)return BKY_IOMCU_PROTOCOL;
        if(le32(h+12)!=0x67)return BKY_IOMCU_OWNERSHIP;
        m.shared_offset=offset;m.tcp=h+20;
    }
    *out=m;return BKY_IOMCU_OK;
}
enum bky_iomcu_result bky_iomcu_amsm_sensor_batch(
    const struct bky_iomcu_message *m,struct bky_sensor_batch *out)
{
    struct bky_sensor_batch b={0};const uint8_t *p;
    if(!m || !out || !m->tcp)return BKY_IOMCU_ARGUMENT;
    if(m->version!=0)return BKY_IOMCU_PROTOCOL; /* AMSM; other TCPs have different headers. */
    if(m->tcp_bytes<24 || m->tcp_bytes>2560)return BKY_IOMCU_LENGTH;
    p=m->tcp;
    if(p[1]!=0x1f)return BKY_IOMCU_PROTOCOL; /* CMD_DATA_REQ */
    b.tag=p[0];b.transaction=p[2];p+=8;
    b.flags=le16(p);b.count=le16(p+2);b.element_bytes=le16(p+4);
    b.interval_ms=le16(p+6);b.timestamp_ns=le64(p+8);b.elements=p+16;
    if((b.flags&~3U) || (!b.count && !(b.flags&1)))return BKY_IOMCU_PROTOCOL;
    if(b.count && (!b.element_bytes || b.element_bytes>64 || (b.count>1 && !b.interval_ms)))
        return BKY_IOMCU_LENGTH;
    if((size_t)b.count*b.element_bytes!=m->tcp_bytes-24)return BKY_IOMCU_LENGTH;
    *out=b;return BKY_IOMCU_OK;
}
enum bky_iomcu_result bky_iomcu_sample_time(const struct bky_sensor_batch *b,
    uint16_t index,uint64_t receive_ns,uint64_t *out)
{
    uint64_t end,back;
    if(!b || !out || index>=b->count)return BKY_IOMCU_ARGUMENT;
    end=(b->flags&2)?b->timestamp_ns:receive_ns;
    back=(uint64_t)(b->count-1-index)*b->interval_ms*1000000;
    if(back>end)return BKY_IOMCU_TIMESTAMP;
    *out=end-back;return BKY_IOMCU_OK;
}
