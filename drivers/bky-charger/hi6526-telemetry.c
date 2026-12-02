// SPDX-License-Identifier: GPL-2.0-only
/* Native source: Huawei hisi_scharger_v600.c/.h, *_regs.h and V510 regs,
 * soc_schargerV600_interface.h. Supports V100/V200/V510/V511 identities.
 * It does not initialize, enable or alter a charger. */
#include "hi6526-telemetry.h"
static int supported(uint16_t v) {return v==0xf3f6 || v==2 || v==0x1005 || v==0x1105;}
static int args(const struct bky_hi6526_bus *b) {return b && b->acquire && b->release && b->read;}
enum bky_hi6526_result bky_hi6526_identify(const struct bky_hi6526_bus *b,
    struct bky_hi6526_identity *out)
{
    struct bky_hi6526_identity id;uint8_t data[4];
    enum bky_hi6526_result r=BKY_HI6526_IO;
    if(!args(b) || !out)return BKY_HI6526_ARGUMENT;
    if(!b->acquire(b->context))return BKY_HI6526_BUSY;
    if(!b->read(b->context,0x2c9,data,4))goto done;
    id.chip_id=(uint32_t)data[0]|((uint32_t)data[1]<<8)|((uint32_t)data[2]<<16)|((uint32_t)data[3]<<24);
    if(id.chip_id==0x3536f3f6U)id.revision=0xf3f6;
    else if(id.chip_id==0x36323536U) {
        if(!b->read(b->context,0x2cd,data,2))goto done;
        id.revision=(uint16_t)(data[0]|((uint16_t)data[1]<<8));
    } else {r=BKY_HI6526_UNKNOWN_CHIP;goto done;}
    if(!supported(id.revision)) {r=BKY_HI6526_UNKNOWN_REVISION;goto done;}
    *out=id;r=BKY_HI6526_OK;
done:
    b->release(b->context);return r;
}
int bky_hi6526_decode_state(uint16_t revision,uint8_t buck,uint8_t charge,
    uint8_t watchdog,uint8_t enable,uint8_t current,uint8_t dpm,uint8_t thermal,
    struct bky_hi6526_state *out)
{
    struct bky_hi6526_state s={0};
    if(!out || !supported(revision))return 0;
    s.buck_ok=!!(buck&1);s.charge_done=(charge&3)==3;
    s.watchdog_fault=(revision==0xf3f6 || revision==2)?!(watchdog&1):!!(watchdog&1);
    s.charge_enabled=!!(enable&0x10);s.configured_charge_ma=(uint16_t)(((current&31)+1)*100);
    s.dpm=!!(dpm&0x40);s.thermal=!!(thermal&2);
    s.buck_raw=buck;s.charge_raw=charge;s.watchdog_raw=watchdog;
    *out=s;return 1;
}
enum bky_hi6526_result bky_hi6526_read_state(const struct bky_hi6526_bus *b,
    const struct bky_hi6526_identity *id,struct bky_hi6526_state *out)
{
    uint8_t values[7];enum bky_hi6526_result r=BKY_HI6526_IO;
    if(!args(b) || !id || !out)return BKY_HI6526_ARGUMENT;
    if(!supported(id->revision))return BKY_HI6526_UNKNOWN_REVISION;
    if((id->revision==0xf3f6 && id->chip_id!=0x3536f3f6U) ||
       (id->revision!=0xf3f6 && id->chip_id!=0x36323536U))return BKY_HI6526_UNKNOWN_CHIP;
    if(!b->acquire(b->context))return BKY_HI6526_BUSY;
    const uint16_t regs[7]={0x2ea,(id->revision==0xf3f6 || id->revision==2)?0x1d9:0x1e0,
        0xf4,0xf1,0x282,0x28a,0x28b};
    for(unsigned i=0;i<7;i++)if(!b->read(b->context,regs[i],values+i,1))goto done;
    if(!bky_hi6526_decode_state(id->revision,values[0],values[1],values[2],values[3],
        values[4],values[5],values[6],out)) {r=BKY_HI6526_UNKNOWN_REVISION;goto done;}
    r=BKY_HI6526_OK;
done:
    b->release(b->context);return r;
}
