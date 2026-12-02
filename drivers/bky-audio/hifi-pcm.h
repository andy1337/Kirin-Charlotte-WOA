/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIFI_PCM_H
#define BKY_HIFI_PCM_H
#include <stddef.h>
#include <stdint.h>
/* Native HiFi one-track PCM wire ABI. Builders do not start DSP, DMA or PA.
 * The Windows endpoint must advertise only tested board routes/formats. */
struct bky_hifi_pcm_format {
    uint32_t channels,rate,period_frames,period_count;
    /* Native enum: 0=S16_LE, 1=S24_LE left aligned in32, 4=S24_3LE.
     * Native S32_LE request maps to1 as well, NOT enum3. */
    uint32_t format;
};
struct bky_hifi_pcm_period {
    uint32_t timestamp;
    uint16_t frames,discard;
};
int bky_hifi_pcm_open(uint8_t out[32],unsigned device,unsigned mode,int low_power,
    const struct bky_hifi_pcm_format *format);
int bky_hifi_pcm_close(uint8_t out[8],unsigned device,unsigned mode);
/* Byte address in TRIGGER/SET_BUF is an OFFSET from native PCM playback
 * buffer0 base, despite the header comment calling it a physical address.
 * The caller provides that entire assigned region and the current period. */
int bky_hifi_pcm_trigger(uint8_t out[20],unsigned device,unsigned mode,unsigned command,
    uint64_t region_base,uint32_t region_bytes,uint64_t period_base,uint32_t period_bytes);
/* Validate against a direction-specific assigned window while keeping wire
 * offsets relative to the common playback-buffer0 base. */
int bky_hifi_pcm_trigger_range(uint8_t out[20],unsigned device,unsigned mode,unsigned command,
    uint64_t wire_base,uint64_t assigned_base,uint32_t assigned_bytes,
    uint64_t period_base,uint32_t period_bytes);
int bky_hifi_pcm_set_buffer(uint8_t out[16],unsigned device,unsigned mode,
    uint64_t region_base,uint32_t region_bytes,uint64_t period_base,uint32_t period_bytes);
int bky_hifi_pcm_set_buffer_range(uint8_t out[16],unsigned device,unsigned mode,
    uint64_t wire_base,uint64_t assigned_base,uint32_t assigned_bytes,
    uint64_t period_base,uint32_t period_bytes);
int bky_hifi_pcm_period(const uint8_t *data,size_t bytes,unsigned device,unsigned mode,
    struct bky_hifi_pcm_period *out);
#endif
