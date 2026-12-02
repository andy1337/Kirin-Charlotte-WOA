/* SPDX-License-Identifier: GPL-2.0-only
 * WiFiCx/WDI PHY data-rate capability values (units: 500 kbit/s).
 * Only board-supported legacy/HT and MP15 two-stream VHT20/40/80 rates.
 */
#ifndef BKY_WIFICX_PHY_RATES_H
#define BKY_WIFICX_PHY_RATES_H
#define BKY_WDI_PHY_RATE_MAX 126u
#define BKY_WDI_PHY_RATE_TX 0x04u
#define BKY_WDI_PHY_RATE_RX 0x02u
struct bky_wdi_phy_rate {unsigned char flags;unsigned short value;};
static unsigned bky_wdi_phy_rate_add(struct bky_wdi_phy_rate *out,unsigned count,unsigned kbps)
{
    unsigned value=(kbps+250)/500;if(!value || value>65535)return count;
    for(unsigned n=0;n<count;n++)if(out[n].value==value)return count;
    if(count<BKY_WDI_PHY_RATE_MAX)out[count++]=(struct bky_wdi_phy_rate){BKY_WDI_PHY_RATE_TX|BKY_WDI_PHY_RATE_RX,(unsigned short)value};
    return count;
}
static unsigned bky_wdi_ht_rates(struct bky_wdi_phy_rate *out,unsigned capacity,unsigned max_width)
{
    if(!out || capacity<BKY_WDI_PHY_RATE_MAX || (max_width!=20 && max_width!=40))return 0;unsigned count=0;
    static const unsigned long20[]={6500,13000,19500,26000,39000,52000,58500,65000};
    static const unsigned short20[]={7200,14400,21700,28900,43300,57800,65000,72200};
    static const unsigned long40[]={13500,27000,40500,54000,81000,108000,121500,135000};
    static const unsigned short40[]={15000,30000,45000,60000,90000,120000,135000,150000};
    for(unsigned width=20;width<=max_width;width+=20)for(unsigned gi=0;gi<2;gi++) {
        const unsigned *rates=width==20?(gi?short20:long20):(gi?short40:long40);
        for(unsigned mcs=0;mcs<16;mcs++)
            count=bky_wdi_phy_rate_add(out,count,rates[mcs&7]*(1+mcs/8));
    }
    return count;
}
static unsigned bky_wdi_vht_rates(struct bky_wdi_phy_rate *out,unsigned capacity)
{
    if(!out || capacity<BKY_WDI_PHY_RATE_MAX)return 0;unsigned count=0;
    static const unsigned long_rate[3][9]={
        {6500,13000,19500,26000,39000,52000,58500,65000,78000},
        {13500,27000,40500,54000,81000,108000,121500,135000,162000},
        {29250,58500,87750,117000,175500,234000,263250,292500,351000}};
    static const unsigned short_rate[3][9]={
        {7200,14400,21700,28900,43300,57800,65000,72200,86700},
        {15000,30000,45000,60000,90000,120000,135000,150000,180000},
        {32500,65000,97500,130000,195000,260000,292500,325000,390000}};
    for(unsigned width=0;width<3;width++)for(unsigned gi=0;gi<2;gi++)
        for(unsigned nss=1;nss<=2;nss++)for(unsigned mcs=0;mcs<=8;mcs++) {
            unsigned rate=(gi?short_rate:long_rate)[width][mcs]*nss;
            count=bky_wdi_phy_rate_add(out,count,rate);
        }
    return count;
}
#endif
