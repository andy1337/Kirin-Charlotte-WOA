/* SPDX-License-Identifier: GPL-2.0-only
 * Ordinary station receive filtering. No monitor/promiscuous mode.
 */
#ifndef BKY_WIFICX_RECEIVE_POLICY_H
#define BKY_WIFICX_RECEIVE_POLICY_H
#define BKY_WIFI_MULTICAST_MAX 64u
struct bky_wifi_receive_policy {
    unsigned filter,count;
    unsigned char multicast[BKY_WIFI_MULTICAST_MAX][6];
};
static int bky_wifi_receive_accept(const struct bky_wifi_receive_policy *policy,
                                   const unsigned char own[6],const unsigned char *frame,unsigned bytes)
{
    if(bytes<14)return 0;
    unsigned broadcast=1,same=1;
    for(unsigned n=0;n<6;n++){if(frame[n]!=0xff)broadcast=0;if(frame[n]!=own[n])same=0;}
    if(broadcast)return (policy->filter&8)!=0;
    if(!(frame[0]&1))return same && (policy->filter&1);
    if(policy->filter&4)return 1;
    if(!(policy->filter&2))return 0;
    for(unsigned i=0;i<policy->count;i++) {
        same=1;for(unsigned n=0;n<6;n++)if(frame[n]!=policy->multicast[i][n])same=0;
        if(same)return 1;
    }
    return 0;
}
#endif
