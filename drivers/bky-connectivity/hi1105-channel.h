/* SPDX-License-Identifier: GPL-2.0-only
 * Board CN channels/indices from unchanged native country initialization and
 * mac_is_channel_num_valid/mac_get_channel_idx_from_num, native-station-abi-r1.
 * Preserve firmware regulatory configuration. All scan visits are passive.
 */
#ifndef BKY_HI1105_CHANNEL_H
#define BKY_HI1105_CHANNEL_H
struct bky_wifi_channel {unsigned char number,band,index;};
static const struct bky_wifi_channel bky_wifi_channels[]={
    {1,0,0},
    {2,0,1},
    {3,0,2},
    {4,0,3},
    {5,0,4},
    {6,0,5},
    {7,0,6},
    {8,0,7},
    {9,0,8},
    {10,0,9},
    {11,0,10},
    {12,0,11},
    {13,0,12},
    {36,1,0},
    {40,1,1},
    {44,1,2},
    {48,1,3},
    {52,1,4},
    {56,1,5},
    {60,1,6},
    {64,1,7},
    {149,1,20},
    {153,1,21},
    {157,1,22},
    {161,1,23},
    {165,1,24},
};
#define BKY_WIFI_CHANNEL_COUNT (sizeof(bky_wifi_channels)/sizeof(bky_wifi_channels[0]))
static const struct bky_wifi_channel *bky_wifi_channel(unsigned number)
{
    for(unsigned n=0;n<BKY_WIFI_CHANNEL_COUNT;n++)
        if(bky_wifi_channels[n].number==number)return &bky_wifi_channels[n];
    return 0;
}
#endif
