/* SPDX-License-Identifier: GPL-2.0-only */
#include "hifi-stream.h"

static void zero_bytes(void *memory,size_t bytes)
{
    uint8_t *p=(uint8_t *)memory;
    while(bytes--)*p++=0;
}

#define BKY_PCM_DEVICE_NORMAL 0u
#define BKY_PCM_PLAYBACK 0u
#define BKY_PCM_CAPTURE 1u
#define BKY_PCM_FORMAT_S16_LE 0u
#define BKY_PCM_FORMAT_S24_LE_LA 1u
#define BKY_PCM_TRIGGER_START 1u
#define BKY_PCM_TRIGGER_STOP 0u
#define BKY_PCM_PERIOD_ELAPSED 0xdd2du
#define BKY_PCM_TRIGGER_CONFIRM 0xdda0u

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0]|((uint16_t)p[1]<<8));
}

static enum bky_hifi_stream_status fail(struct bky_hifi_stream *s,
    enum bky_hifi_stream_status status)
{
    if(s) { s->state=BKY_HIFI_STREAM_FAULT; s->fault=status; }
    return status;
}

static int ops_valid(const struct bky_hifi_stream_ops *ops)
{
    return ops && ops->send && ops->period;
}

static int geometry_valid(const struct bky_hifi_stream_config *c)
{
    uint64_t offset,end;
    if(!c->wire_base || !c->assigned_base || !c->assigned_bytes ||
       c->assigned_base<c->wire_base || c->assigned_base>UINT64_MAX-c->assigned_bytes)
        return 0;
    offset=c->assigned_base-c->wire_base;
    end=offset+c->assigned_bytes;
    return end<=(uint64_t)UINT32_MAX+1u;
}

static int profile_valid(const struct bky_hifi_stream_config *c)
{
    uint32_t bytes_per_frame;
    if(c->device!=BKY_PCM_DEVICE_NORMAL || c->channels!=2 || c->rate!=48000 ||
       c->period_frames!=480 || c->period_count!=2)return 0;
    if(c->mode==BKY_PCM_PLAYBACK) {
        if(c->format!=BKY_PCM_FORMAT_S24_LE_LA)return 0;
        bytes_per_frame=8; /* Native S24_LE is left-aligned in 32-bit slots. */
    } else if(c->mode==BKY_PCM_CAPTURE) {
        if(c->format!=BKY_PCM_FORMAT_S16_LE)return 0;
        bytes_per_frame=4;
    } else return 0;
    if(c->period_frames>UINT32_MAX/bytes_per_frame)return 0;
    return c->period_bytes==c->period_frames*bytes_per_frame &&
        c->assigned_bytes/2>=c->period_bytes && geometry_valid(c);
}

void bky_hifi_stream_init(struct bky_hifi_stream *s)
{
    if(s)zero_bytes(s,sizeof(*s));
}

enum bky_hifi_stream_status bky_hifi_stream_open(struct bky_hifi_stream *s,
    const struct bky_hifi_stream_ops *ops,const struct bky_hifi_stream_config *c)
{
    uint8_t message[32];
    struct bky_hifi_pcm_format f;
    if(!s || !ops_valid(ops) || !c || !geometry_valid(c))
        return BKY_HIFI_STREAM_ARGUMENT;
    if(c->mode!=BKY_PCM_PLAYBACK && c->mode!=BKY_PCM_CAPTURE)
        return BKY_HIFI_STREAM_ARGUMENT;
    if(!profile_valid(c))return BKY_HIFI_STREAM_UNSUPPORTED;
    if(s->state!=BKY_HIFI_STREAM_EMPTY && s->state!=BKY_HIFI_STREAM_CLOSED)
        return BKY_HIFI_STREAM_BAD_STATE;
    f.channels=c->channels;f.rate=c->rate;f.period_frames=c->period_frames;
    f.period_count=c->period_count;f.format=c->format;
    if(!bky_hifi_pcm_open(message,c->device,c->mode,0,&f))
        return BKY_HIFI_STREAM_ARGUMENT;
    /* Retain config on send failure: the DSP may have accepted a partial IPC. */
    s->config=*c;s->state=BKY_HIFI_STREAM_OPEN;
    if(ops->send(ops->context,message,sizeof(message))!=0)
        return fail(s,BKY_HIFI_STREAM_TRANSPORT_ERROR);
    s->active_slot=0;s->completed_periods=0;s->submitted_periods=0;
    s->fault=BKY_HIFI_STREAM_OK;
    return BKY_HIFI_STREAM_OK;
}

static uint32_t slot_offset(const struct bky_hifi_stream *s,unsigned slot)
{
    return (uint32_t)((uint64_t)slot*s->config.period_bytes);
}

static int transfer_period(const struct bky_hifi_stream *s,
    const struct bky_hifi_stream_ops *ops,enum bky_hifi_period_phase phase,
    unsigned slot,int discard)
{
    return ops->period(ops->context,phase,slot,slot_offset(s,slot),
        s->config.period_bytes,discard);
}

enum bky_hifi_stream_status bky_hifi_stream_start(struct bky_hifi_stream *s,
    const struct bky_hifi_stream_ops *ops)
{
    uint8_t message[20];
    if(!s || !ops_valid(ops))return BKY_HIFI_STREAM_ARGUMENT;
    if(s->state!=BKY_HIFI_STREAM_OPEN)return BKY_HIFI_STREAM_BAD_STATE;
    if(transfer_period(s,ops,BKY_HIFI_PERIOD_SUBMIT,0,0)!=0)
        return fail(s,BKY_HIFI_STREAM_CALLBACK_ERROR);
    if(!bky_hifi_pcm_trigger_range(message,s->config.device,s->config.mode,
       BKY_PCM_TRIGGER_START,s->config.wire_base,s->config.assigned_base,
       s->config.assigned_bytes,s->config.assigned_base,s->config.period_bytes))
        return fail(s,BKY_HIFI_STREAM_ARGUMENT);
    if(ops->send(ops->context,message,sizeof(message))!=0)
        return fail(s,BKY_HIFI_STREAM_TRANSPORT_ERROR);
    s->active_slot=0;s->submitted_periods=1;s->completed_periods=0;
    s->state=BKY_HIFI_STREAM_RUNNING;
    return BKY_HIFI_STREAM_OK;
}

enum bky_hifi_stream_status bky_hifi_stream_period(struct bky_hifi_stream *s,
    const struct bky_hifi_stream_ops *ops,const uint8_t *message,size_t bytes)
{
    struct bky_hifi_pcm_period p;
    if(!s || !ops_valid(ops) || !message)return BKY_HIFI_STREAM_ARGUMENT;
    if(bytes<8)return BKY_HIFI_STREAM_BAD_MESSAGE;
    if(get16(message)!=BKY_PCM_PERIOD_ELAPSED)return BKY_HIFI_STREAM_NOT_FOR_STREAM;
    if(get16(message+2)!=s->config.device || get16(message+4)!=s->config.mode)
        return BKY_HIFI_STREAM_NOT_FOR_STREAM;
    if(s->state!=BKY_HIFI_STREAM_RUNNING)return BKY_HIFI_STREAM_BAD_STATE;
    if(!bky_hifi_pcm_period(message,bytes,s->config.device,s->config.mode,&p))
        return fail(s,BKY_HIFI_STREAM_BAD_MESSAGE);
    if(p.frames==0)return BKY_HIFI_STREAM_OK;
    /* A two-packet endpoint cannot safely recover if more than its ring has
     * elapsed before the mailbox callback runs. Fail closed before reuse. */
    if(p.frames>s->config.period_count)return fail(s,BKY_HIFI_STREAM_BAD_MESSAGE);
    for(unsigned n=0;n<p.frames;n++) {
        unsigned completed=s->active_slot;
        if(transfer_period(s,ops,BKY_HIFI_PERIOD_COMPLETE,completed,p.discard)!=0)
            return fail(s,BKY_HIFI_STREAM_CALLBACK_ERROR);
        s->completed_periods++;
        if(p.discard)return fail(s,BKY_HIFI_STREAM_DROPPED_PERIOD);
        unsigned next=(completed+1u)%s->config.period_count;
        uint64_t address=s->config.assigned_base+slot_offset(s,next);
        uint8_t set_buffer[16];
        if(transfer_period(s,ops,BKY_HIFI_PERIOD_SUBMIT,next,0)!=0)
            return fail(s,BKY_HIFI_STREAM_CALLBACK_ERROR);
        if(!bky_hifi_pcm_set_buffer_range(set_buffer,s->config.device,s->config.mode,
           s->config.wire_base,s->config.assigned_base,s->config.assigned_bytes,
           address,s->config.period_bytes))
            return fail(s,BKY_HIFI_STREAM_ARGUMENT);
        if(ops->send(ops->context,set_buffer,sizeof(set_buffer))!=0)
            return fail(s,BKY_HIFI_STREAM_TRANSPORT_ERROR);
        s->active_slot=next;s->submitted_periods++;
    }
    return BKY_HIFI_STREAM_OK;
}

enum bky_hifi_stream_status bky_hifi_stream_stop(struct bky_hifi_stream *s,
    const struct bky_hifi_stream_ops *ops)
{
    uint8_t message[20];
    if(!s || !ops_valid(ops))return BKY_HIFI_STREAM_ARGUMENT;
    if(s->state!=BKY_HIFI_STREAM_RUNNING)return BKY_HIFI_STREAM_BAD_STATE;
    if(!bky_hifi_pcm_trigger_range(message,s->config.device,s->config.mode,
       BKY_PCM_TRIGGER_STOP,s->config.wire_base,s->config.assigned_base,
       s->config.assigned_bytes,0,0))return fail(s,BKY_HIFI_STREAM_ARGUMENT);
    if(ops->send(ops->context,message,sizeof(message))!=0)
        return fail(s,BKY_HIFI_STREAM_TRANSPORT_ERROR);
    s->state=BKY_HIFI_STREAM_STOPPING;
    return BKY_HIFI_STREAM_OK;
}

enum bky_hifi_stream_status bky_hifi_stream_stop_complete(struct bky_hifi_stream *s,
    const uint8_t *message,size_t bytes)
{
    if(!s || !message)return BKY_HIFI_STREAM_ARGUMENT;
    if(s->state!=BKY_HIFI_STREAM_STOPPING)return BKY_HIFI_STREAM_BAD_STATE;
    if(bytes!=16 || get16(message)!=BKY_PCM_TRIGGER_CONFIRM ||
       get16(message+2)!=s->config.device || get16(message+4)!=s->config.mode ||
       get16(message+6)!=0 || get16(message+14)>1)
        return fail(s,BKY_HIFI_STREAM_BAD_MESSAGE);
    s->state=BKY_HIFI_STREAM_OPEN;
    return BKY_HIFI_STREAM_OK;
}

enum bky_hifi_stream_status bky_hifi_stream_close(struct bky_hifi_stream *s,
    const struct bky_hifi_stream_ops *ops)
{
    uint8_t message[8];
    if(!s || !ops_valid(ops))return BKY_HIFI_STREAM_ARGUMENT;
    if(s->state!=BKY_HIFI_STREAM_OPEN)return BKY_HIFI_STREAM_BAD_STATE;
    if(!bky_hifi_pcm_close(message,s->config.device,s->config.mode))
        return BKY_HIFI_STREAM_ARGUMENT;
    if(ops->send(ops->context,message,sizeof(message))!=0)
        return fail(s,BKY_HIFI_STREAM_TRANSPORT_ERROR);
    s->state=BKY_HIFI_STREAM_CLOSED;
    zero_bytes(&s->config,sizeof(s->config));
    return BKY_HIFI_STREAM_OK;
}

enum bky_hifi_stream_status bky_hifi_stream_dsp_quiesced(struct bky_hifi_stream *s)
{
    if(!s)return BKY_HIFI_STREAM_ARGUMENT;
    if(s->state!=BKY_HIFI_STREAM_FAULT && s->state!=BKY_HIFI_STREAM_STOPPING)
        return BKY_HIFI_STREAM_BAD_STATE;
    /* Caller asserts that DSP stop/reset was confirmed outside this module. */
    zero_bytes(&s->config,sizeof(s->config));
    s->active_slot=0;s->completed_periods=0;s->submitted_periods=0;
    s->fault=BKY_HIFI_STREAM_OK;s->state=BKY_HIFI_STREAM_CLOSED;
    return BKY_HIFI_STREAM_OK;
}
