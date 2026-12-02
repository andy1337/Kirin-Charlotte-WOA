// SPDX-License-Identifier: GPL-2.0-only
#include "battery-temperature.h"
/* Vendor hi6xxx_coul.c:g_t_v_table / adc_to_temp_permille (v900 branch).
 * The native function's name says permille but its result is integer C. */
static const int Ntc[][2] = {
    {-273,4095},{-40,3764},{-36,3689},{-32,3602},{-28,3500},{-24,3387},
    {-20,3261},{-16,3122},{-12,2973},{-8,2814},{-4,2650},{0,2480},
    {4,2308},{8,2136},{12,1967},{16,1803},{20,1646},{24,1497},
    {28,1360},{32,1230},{36,1111},{40,1001},{44,903},{48,812},
    {52,729},{56,655},{60,590},{64,531},{74,406},{84,313},{125,110}
};
int bky_battery_ntc_deci_c(uint16_t adc, int32_t *temperature)
{
    int c;
    if (!temperature || adc < 110 || adc > 3764) return 0;
    for (unsigned i=1; i<31; ++i) {
        if (adc == Ntc[i][1]) { *temperature=Ntc[i][0]*10; return 1; }
        if (adc > Ntc[i][1]) {
            c=Ntc[i-1][0]+((int)adc-Ntc[i-1][1])*(Ntc[i][0]-Ntc[i-1][0])/
                (Ntc[i][1]-Ntc[i-1][1]);
            *temperature=c*10; return 1;
        }
    }
    return 0;
}
enum bky_gauge_read_result bky_battery_temperature_read(
    const struct bky_gauge_bus *b, uint16_t *adc, int32_t *temperature)
{
    enum bky_gauge_read_result result=BKY_GAUGE_UNSTABLE;
    uint8_t enable,after,high,low,high_after;
    uint16_t code;int32_t t;
    if (!b || !adc || !temperature || !b->acquire || !b->release || !b->read8)
        return BKY_GAUGE_ARGUMENT;
    if (!b->acquire(b->context)) return BKY_GAUGE_BUSY;
#define READ(reg,out) do { if(!b->read8(b->context,reg,&out)) {result=BKY_GAUGE_IO_ERROR;goto done;} } while(0)
    READ(0x8040,enable);
    if (!(enable&1)) {result=BKY_GAUGE_UNSUPPORTED;goto done;}
    for(unsigned attempt=0;attempt<3;attempt++) {
        READ(0x8018,high);READ(0x8017,low);READ(0x8018,high_after);
        if(high!=high_after)continue;
        READ(0x8040,after);
        if(enable!=after) {result=BKY_GAUGE_UNSTABLE;goto done;}
        code=((uint16_t)high<<8)|low;
        if(!bky_battery_ntc_deci_c(code,&t)) {result=BKY_GAUGE_UNSUPPORTED;goto done;}
        *adc=code;*temperature=t;result=BKY_GAUGE_OK;break;
    }
done:
#undef READ
    b->release(b->context);return result;
}
