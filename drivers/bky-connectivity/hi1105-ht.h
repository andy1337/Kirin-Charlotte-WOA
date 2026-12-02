/* SPDX-License-Identifier: GPL-2.0-only
 * Bounded HT20 negotiation: two spatial streams, ordinary WMM, no A-MSDU.
 * MP13's native mac_user_ht_hdl is 40 bytes (independent native ABI check).
 */
#ifndef BKY_HI1105_HT_H
#define BKY_HI1105_HT_H
#include "hi1105-bss.h"
static unsigned bky_wifi_ht20_ies(const unsigned char *ies,unsigned bytes,
                                 unsigned require_wmm,unsigned char out[40])
{
    const unsigned char *ht=0,*op=0;unsigned wmm=0;
    for(unsigned at=0;at+2<=bytes;) {
        unsigned id=ies[at],n=ies[at+1];if(n>bytes-at-2)return 0;
        const unsigned char *p=ies+at+2;
        if(id==45 && n==26)ht=p;
        if(id==61 && n==22)op=p;
        if(id==221 && n>=7 && !p[0] && p[1]==0x50 && p[2]==0xf2 &&
           p[3]==2 && p[4]<=1 && p[5]==1)wmm=1;
        at+=n+2;
    }
    if(!ht || !ht[3] || (require_wmm && !wmm))return 0;
    for(unsigned n=0;n<40;n++)out[n]=0;
    unsigned smps=(ht[0]>>2)&3;
    out[0]=1;out[1]=ht[2]&3;out[2]=(ht[2]>>2)&7;
    /* HT20, no LDPC/STBC/beamforming/40MHz claims. Honor peer SMPS. */
    out[4]=(unsigned char)((smps==0?1:smps==1?2:3)<<2 | (ht[0]&32));
    out[6]=ht[3];out[7]=(unsigned char)(smps?ht[4]:0);
    if(op) {
        /* Preserve actual protection/RIFS information, use a 20MHz channel. */
        out[17]=(unsigned char)((op[1]&8)|((op[2]&3)<<4)|((op[2]&4)<<4)|((op[3]&0x10)<<3));
        out[18]=(unsigned char)((op[4]&0xc0)>>6 | (op[5]&1)<<2 | (op[5]&2)<<2 |
                               (op[5]&0x40)>>2 | (op[5]&0x80)>>2);
        for(unsigned n=0;n<16;n++)out[20+n]=op[6+n];
    }
    return 1;
}
static unsigned bky_wifi_ht20(const struct bky_wifi_bss *bss,unsigned char out[40])
{return bky_wifi_ht20_ies(bss->ies,bss->ie_bytes,1,out);}
#endif
