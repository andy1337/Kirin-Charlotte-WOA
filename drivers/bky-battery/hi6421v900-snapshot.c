// SPDX-License-Identifier: GPL-2.0-only
#include "hi6421v900-snapshot.h"

/* Fixed telemetry register list from hi6421v900_coul.h and the Charlotte
 * PMIC interface. Never read IRQ acknowledgements or arbitrary registers. */
static int allowed(uint16_t reg)
{
    return reg==0 || reg==6 || reg==0x422 ||
        (reg>=0x41d && reg<=0x420) ||
        (reg>=0x4010 && reg<=0x4021) ||
        (reg>=0x4037 && reg<=0x403c);
}
static enum bky_gauge_read_result byte(const struct bky_gauge_bus *b,
    uint16_t reg, uint8_t *v)
{
    if (!allowed(reg)) return BKY_GAUGE_ARGUMENT;
    return b->read8(b->context,reg,v) ? BKY_GAUGE_OK : BKY_GAUGE_IO_ERROR;
}
static enum bky_gauge_read_result coherent(const struct bky_gauge_bus *b,
    uint16_t reg, unsigned width, uint64_t *value)
{
    for (unsigned attempt=0; attempt<3; attempt++) {
        uint8_t before[5]={0},after[5]={0},low;
        enum bky_gauge_read_result r;
        /* Check EVERY upper byte around the low-byte sample, including
         * middle-byte carries. Two complete identical reads would reject
         * a normally advancing coulomb counter at substantial current. */
        for (unsigned i=1; i<width; i++) {
            r=byte(b,(uint16_t)(reg+i),&before[i]);
            if (r!=BKY_GAUGE_OK) return r;
        }
        r=byte(b,reg,&low); if (r!=BKY_GAUGE_OK) return r;
        unsigned stable=1;
        for (unsigned i=1; i<width; i++) {
            r=byte(b,(uint16_t)(reg+i),&after[i]);
            if (r!=BKY_GAUGE_OK) return r;
            if (before[i]!=after[i]) stable=0;
        }
        if (stable) {
            uint64_t v=low;
            for (unsigned i=1; i<width; i++) v|=(uint64_t)after[i]<<(8*i);
            *value=v; return BKY_GAUGE_OK;
        }
    }
    return BKY_GAUGE_UNSTABLE;
}
enum bky_gauge_read_result bky_hi6421v900_snapshot(
    const struct bky_gauge_bus *b, struct bky_gauge_snapshot *output)
{
    struct bky_gauge_snapshot s={0}; uint64_t v;
    enum bky_gauge_read_result result=BKY_GAUGE_OK;
    uint8_t level_after,version_after; uint16_t ocv_after,temp_after;
    if (!b || !output || !b->acquire || !b->release || !b->read8)
        return BKY_GAUGE_ARGUMENT;
    if (!b->acquire(b->context)) return BKY_GAUGE_BUSY;
#define READ8(reg,dst) do { result=byte(b,reg,&(dst)); if(result!=BKY_GAUGE_OK) goto done; } while(0)
#define READ(reg,width,dst) do { result=coherent(b,reg,width,&v); if(result!=BKY_GAUGE_OK) goto done; dst=v; } while(0)
    READ8(0,s.version);
    if (s.version!=0x36) { result=BKY_GAUGE_UNSUPPORTED; goto done; }
    READ(0x41d,2,s.saved_ocv16);
    READ(0x41f,2,v); s.saved_ocv_temperature=(int16_t)(uint16_t)v;
    READ8(0x422,s.ocv_level);
    READ(0x4010,5,s.counters.out40);
    READ(0x4015,5,s.counters.in40);
    READ(0x401a,4,s.counters.charge_seconds);
    READ(0x401e,4,s.counters.discharge_seconds);
    READ(0x403a,3,s.voltage24);
    READ(0x4037,3,s.current24);
    READ(0x41d,2,ocv_after);
    READ(0x41f,2,temp_after);
    READ8(0x422,level_after);
    READ8(0,s.version); version_after=s.version;
    if (version_after!=0x36 || ocv_after!=s.saved_ocv16 ||
        temp_after!=(uint16_t)s.saved_ocv_temperature || level_after!=s.ocv_level) {
        result=BKY_GAUGE_UNSTABLE; goto done;
    }
    READ8(6,s.status0); /* VBUS-present is status0 bit1, not net charging. */
    *output=s;
done:
    b->release(b->context);
#undef READ
#undef READ8
    return result;
}
