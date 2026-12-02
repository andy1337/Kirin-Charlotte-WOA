// SPDX-License-Identifier: GPL-2.0-only
/* Huawei audio_pcm_hifi.c/.h and audio_common_msg_id.h. Explicit LE encoding
 * avoids OS ABI packing differences and leaves output unchanged on failure. */
#include "hifi-pcm.h"
static void put16(uint8_t *p,uint16_t x) {p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);}
static void put32(uint8_t *p,uint32_t x) {put16(p,(uint16_t)x);put16(p+2,(uint16_t)(x>>16));}
static uint16_t get16(const uint8_t *p) {return (uint16_t)(p[0]|(uint16_t)p[1]<<8);}
static uint32_t get32(const uint8_t *p) {return get16(p)|(uint32_t)get16(p+2)<<16;}
static int identity(unsigned d,unsigned m) {return d<10 && m<2;}
static void header(uint8_t *b,uint16_t msg,unsigned d,unsigned m)
{put16(b,msg);put16(b+2,(uint16_t)d);put16(b+4,(uint16_t)m);}
static void copy(uint8_t *out,const uint8_t *b,size_t bytes)
{for(size_t i=0;i<bytes;i++)out[i]=b[i];}
int bky_hifi_pcm_open(uint8_t out[32],unsigned d,unsigned m,int low,
    const struct bky_hifi_pcm_format *f)
{
    static const unsigned rates[]={8000,11025,12000,16000,22050,24000,32000,
        44100,48000,88200,96000,176400,192000,384000};
    /* Transport bounds, not a claim of supported speaker hardware formats. */
    if(!out || !f || !identity(d,m) || (low!=0 && low!=1) || !f->channels ||
       f->channels>30 || !f->rate || !f->period_frames || !f->period_count ||
       (f->format!=0 && f->format!=1 && f->format!=4))return 0;
    unsigned rate_ok=0;
    for(unsigned i=0;i<sizeof(rates)/sizeof(rates[0]);i++)if(f->rate==rates[i])rate_ok=1;
    if(!rate_ok)return 0;
    uint8_t b[32]={0};header(b,0xdd25,d,m);put16(b+8,(uint16_t)low);
    put32(b+12,f->channels);put32(b+16,f->rate);put32(b+20,f->period_frames);
    put32(b+24,f->period_count);put32(b+28,f->format);copy(out,b,sizeof(b));return 1;
}
int bky_hifi_pcm_close(uint8_t out[8],unsigned d,unsigned m)
{
    if(!out || !identity(d,m))return 0;
    uint8_t b[8]={0};header(b,0xdd26,d,m);copy(out,b,sizeof(b));return 1;
}
static int region_from_wire(uint64_t wire_base,uint64_t assigned_base,
    uint32_t assigned_bytes,uint64_t address,uint32_t bytes,uint32_t *offset)
{
    uint64_t assigned_offset,period_offset;
    if(!wire_base || !assigned_bytes || !bytes || bytes>assigned_bytes ||
       assigned_base<wire_base || assigned_base>UINT64_MAX-assigned_bytes ||
       address<assigned_base || address-assigned_base>assigned_bytes-bytes ||
       address<wire_base)return 0;
    assigned_offset=assigned_base-wire_base;
    period_offset=address-wire_base;
    /* DSP wire addresses are 32-bit relative offsets. Keep the entire
     * assigned window and period inside that address space, including the
     * final byte, so neither range can wrap at 4 GiB. */
    if(assigned_offset>UINT32_MAX ||
       (uint64_t)assigned_bytes-1u>(uint64_t)UINT32_MAX-assigned_offset ||
       period_offset>UINT32_MAX ||
       (uint64_t)bytes-1u>(uint64_t)UINT32_MAX-period_offset)return 0;
    *offset=(uint32_t)period_offset;return 1;
}
int bky_hifi_pcm_trigger_range(uint8_t out[20],unsigned d,unsigned m,unsigned command,
    uint64_t wire_base,uint64_t assigned_base,uint32_t assigned_bytes,
    uint64_t address,uint32_t bytes)
{
    if(!out || !identity(d,m) || command>6 || command==2)return 0;
    uint8_t b[20]={0};uint32_t offset=0;
    if(command==1 || command==4 || command==6) {
        if(!region_from_wire(wire_base,assigned_base,assigned_bytes,address,bytes,&offset))return 0;
        put32(b+12,offset);put32(b+16,bytes);
    }
    header(b,0xdd2a,d,m);put16(b+8,(uint16_t)command);copy(out,b,sizeof(b));return 1;
}
int bky_hifi_pcm_trigger(uint8_t out[20],unsigned d,unsigned m,unsigned command,
    uint64_t base,uint32_t size,uint64_t address,uint32_t bytes)
{
    /* Legacy same-base form. ALSA native STOP0 START1 PAUSE_PUSH3. */
    return bky_hifi_pcm_trigger_range(out,d,m,command,base,base,size,address,bytes);
}
int bky_hifi_pcm_set_buffer_range(uint8_t out[16],unsigned d,unsigned m,
    uint64_t wire_base,uint64_t assigned_base,uint32_t assigned_bytes,
    uint64_t address,uint32_t bytes)
{
    uint32_t offset;
    if(!out || !identity(d,m) ||
       !region_from_wire(wire_base,assigned_base,assigned_bytes,address,bytes,&offset))return 0;
    uint8_t b[16]={0};header(b,0xdd2c,d,m);put32(b+8,offset);put32(b+12,bytes);
    copy(out,b,sizeof(b));return 1;
}
int bky_hifi_pcm_set_buffer(uint8_t out[16],unsigned d,unsigned m,
    uint64_t base,uint32_t size,uint64_t address,uint32_t bytes)
{
    return bky_hifi_pcm_set_buffer_range(out,d,m,base,base,size,address,bytes);
}
int bky_hifi_pcm_period(const uint8_t *b,size_t n,unsigned d,unsigned m,
    struct bky_hifi_pcm_period *out)
{
    if(!b || !out || !identity(d,m) || n!=16 || get16(b)!=0xdd2d ||
       get16(b+2)!=d || get16(b+4)!=m || get16(b+6) ||
       get16(b+12)>10 || get16(b+14)>1)return 0;
    *out=(struct bky_hifi_pcm_period){get32(b+8),get16(b+12),get16(b+14)};return 1;
}
