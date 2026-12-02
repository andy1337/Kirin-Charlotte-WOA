// SPDX-License-Identifier: GPL-2.0-only
/* Huawei hisi_scharger_v600.c set_input/charge_current, GAP, CV, termination,
 * watchdog; register definitions from native charlotte soc/V510 headers. */
#include "hi6526-v510-setpoints.h"
int bky_hi6526_v510_input(unsigned ma,const struct bky_hi6526_input_context *c,
    struct bky_hi6526_field *out)
{
    static const unsigned threshold[]={130,200,300,400,475,600,700,800,825,1000};
    if(!out || !c || !ma || ma>20000 || c->vbus_mv<4000 || c->vbus_mv>20000 ||
       c->input_limit>1 || c->factory>1 || c->calibration>1)return 0;
    unsigned max=c->vbus_mv<9000?2500:c->vbus_mv<12000?1400:1200;
    if(c->input_limit)max=c->vbus_mv<9000?(c->factory?1500:1100):
        c->vbus_mv<12000?(c->factory?825:600):475;
    if(ma>max)ma=max;
    unsigned code=ma>=1000?ma/100:0;
    for(unsigned i=1;i<10;i++)if(ma>=threshold[i-1] && ma<threshold[i])code=i;
    if(c->calibration && code>1)--code;
    *out=(struct bky_hi6526_field){0x2d0,0xf8,3,(uint8_t)code};return 1;
}
int bky_hi6526_v510_charge(unsigned ma,unsigned battery_mv,unsigned bias,
    int wireless,struct bky_hi6526_field *out)
{
    if(!out || !ma || ma>20000 || battery_mv<2000 || battery_mv>5000 || bias>400 ||
       (wireless!=0 && wireless!=1))return 0;
    /* Native feedback bypasses accumulated correction below 1A. */
    if(ma>=1000)ma=ma>bias?ma-bias:0;
    if(battery_mv<=3400 || ma<=300)ma=ma*160/100;
    else if(ma<640)ma=300*160/100;
    unsigned max=wireless?2800:2500;
    if(ma>max)ma=max;
    if(ma<160)ma=160;
    *out=(struct bky_hi6526_field){0x282,0x1f,0,(uint8_t)(ma/160-1)};return 1;
}
int bky_hi6526_v510_voltage(unsigned mv,struct bky_hi6526_field *out)
{
    if(!out || !mv || mv>20000)return 0;
    if(mv<4000)mv=4000;
    if(mv>4516)mv=4516;
    *out=(struct bky_hi6526_field){0x283,0x7c,2,(uint8_t)((mv-4000)*1000/16600)};return 1;
}
int bky_hi6526_v510_termination(unsigned ma,struct bky_hi6526_field *out)
{
    if(!out || !ma || ma>20000)return 0;
    *out=(struct bky_hi6526_field){0x288,0xc0,6,3};return 1;
}
int bky_hi6526_v510_watchdog(unsigned seconds,struct bky_hi6526_field *out)
{
    if(!out || !seconds || seconds>255)return 0;
    unsigned code=seconds>=80?7:seconds>=40?6:seconds>=20?5:seconds>=10?4:seconds>=2?3:2;
    *out=(struct bky_hi6526_field){0xed,7,0,(uint8_t)code};return 1;
}
