/* SPDX-License-Identifier: MIT */
#include "hufs-policy.h"
static void copy(bky_u8 *d,const bky_u8 *s,bky_u32 n){while(n--)*d++=*s++;}
static void zero(bky_u8 *d,bky_u32 n){while(n--)*d++=0;}
static int equal(const bky_u8 *a,const bky_u8 *b,bky_u32 n){while(n--)if(*a++!=*b++)return 0;return 1;}
static int empty(const bky_u8 *p,bky_u32 n){while(n--)if(*p++)return 0;return 1;}
bky_u32 bky_policy_get32(const bky_u8 *p){return (bky_u32)p[0]|(bky_u32)p[1]<<8|(bky_u32)p[2]<<16|(bky_u32)p[3]<<24;}
bky_u64 bky_policy_get64(const bky_u8 *p){return bky_policy_get32(p)|((bky_u64)bky_policy_get32(p+4)<<32);}
void bky_policy_put32(bky_u8 *p,bky_u32 n){for(unsigned i=0;i<4;i++){p[i]=(bky_u8)n;n>>=8;}}
void bky_policy_put64(bky_u8 *p,bky_u64 n){bky_policy_put32(p,(bky_u32)n);bky_policy_put32(p+4,(bky_u32)(n>>32));}
static bky_u32 crc_zero(const bky_u8 *p,bky_u32 n,bky_u32 skip,bky_u32 bytes){
    bky_u32 c=~0u;for(bky_u32 j=0;j<n;j++){
        c^=j>=skip && j-skip<bytes?0:p[j];
        for(unsigned i=0;i<8;i++)c=(c>>1)^(0xedb88320u&(0u-(c&1)));
    }return ~c;
}
bky_u32 bky_policy_crc(const bky_u8 *p,bky_u32 n){return crc_zero(p,n,n,0);}
bky_u32 bky_policy_header_crc(const bky_u8 *p){return crc_zero(p+36,4096-36,188-36,4);}
static int arena(bky_u64 first,bky_u64 last){
    return first<=last && ((first>=326656 && last<=2719231) ||
                          (first>=3225088 && last<=BKY_POLICY_LAST-34));
}
static int gpt_header(const bky_u8 *h,bky_u64 current,bky_u64 backup,bky_u64 entries){
    static const bky_u8 sig[8]={'E','F','I',' ','P','A','R','T'};
    bky_u32 size=bky_policy_get32(h+12);
    return equal(h,sig,8) && bky_policy_get32(h+8)==0x10000 && size>=92 && size<=4096 &&
        bky_policy_get32(h+16)==crc_zero(h,size,16,4) && !bky_policy_get32(h+20) &&
        bky_policy_get64(h+24)==current && bky_policy_get64(h+32)==backup &&
        bky_policy_get64(h+72)==entries && bky_policy_get32(h+80)==128 && bky_policy_get32(h+84)==128;
}
static void seal_gpt(bky_u8 *h){bky_policy_put32(h+16,crc_zero(h,bky_policy_get32(h+12),16,4));}
static int config_valid(const bky_u8 *c){
    return c && equal(c+36,(const bky_u8 *)"BKW1",4) && bky_policy_get32(c+40)==1 &&
        bky_policy_get32(c+44)==BKY_POLICY_BYTES && bky_policy_get64(c+56)==BKY_POLICY_LAST &&
        bky_policy_get32(c+52)<=BKY_POLICY_MAX_RANGES && bky_policy_get32(c+108)<=63 &&
        bky_policy_header_crc(c)==bky_policy_get32(c+188);
}
static int selected(const bky_u8 *c,const bky_u8 *e){
    for(bky_u32 i=0;i<bky_policy_get32(c+52);i++){
        const bky_u8 *r=c+BKY_POLICY_RANGES+i*BKY_POLICY_RANGE_BYTES;
        if(equal(r,e+16,16) && bky_policy_get64(r+16)==bky_policy_get64(e+32) &&
           bky_policy_get64(r+24)==bky_policy_get64(e+40) && bky_policy_get32(r+32)==1)return 1;
    }return 0;
}
static int ranges_valid(const bky_u8 *t,const bky_u8 *entries){
    for(bky_u32 i=0;i<bky_policy_get32(t+52);i++){
        const bky_u8 *r=t+BKY_POLICY_RANGES+i*BKY_POLICY_RANGE_BYTES;unsigned found=0;
        if(empty(r,16) || bky_policy_get32(r+32)!=1 || bky_policy_get32(r+36) ||
           !arena(bky_policy_get64(r+16),bky_policy_get64(r+24)))return 0;
        for(unsigned j=0;j<128;j++){
            const bky_u8 *e=entries+j*128;
            if(!empty(e,16) && equal(e+16,r,16) && bky_policy_get64(e+32)==bky_policy_get64(r+16) &&
               bky_policy_get64(e+40)==bky_policy_get64(r+24))found++;
        }
        if(found!=1)return 0;
        for(bky_u32 j=0;j<i;j++){
            const bky_u8 *q=t+BKY_POLICY_RANGES+j*BKY_POLICY_RANGE_BYTES;
            if(!(bky_policy_get64(r+24)<bky_policy_get64(q+16) ||
                 bky_policy_get64(q+24)<bky_policy_get64(r+16)))return 0;
        }
    }return 1;
}
static int entries_valid(const bky_u8 *entries,bky_u64 high){
    for(unsigned i=0;i<128;i++){
        const bky_u8 *e=entries+i*128;
        if(empty(e,16))continue;
        bky_u64 first=bky_policy_get64(e+32),last=bky_policy_get64(e+40);
        if(empty(e+16,16) || first<34 || first>last || last>high)return 0;
        for(unsigned j=0;j<i;j++){
            const bky_u8 *q=entries+j*128;if(empty(q,16))continue;
            if(equal(e+16,q+16,16) || !(last<bky_policy_get64(q+32) || bky_policy_get64(q+40)<first))return 0;
        }
    }return 1;
}
int bky_policy_prepare(bky_u8 *t,const bky_u8 *c,const bky_u8 *raw){
    if(!t || !raw || !config_valid(c) || !gpt_header(raw+4096,1,BKY_POLICY_LAST,2) ||
       bky_policy_get32(raw+4096+88)!=bky_policy_crc(raw+8192,16384) ||
       !equal(c+64,raw+4096+56,16) || !entries_valid(raw+8192,BKY_POLICY_LAST) ||
       !ranges_valid(c,raw+8192))return -1;
    zero(t,BKY_POLICY_BYTES);copy(t,c,4096);copy(t+BKY_POLICY_PRIMARY,raw,6*4096);
    bky_policy_put32(t+176,bky_policy_get32(raw+4096+16));
    bky_policy_put32(t+180,bky_policy_get32(raw+4096+88));
    bky_u8 *primary=t+BKY_POLICY_PRIMARY,*h=primary+4096,*entries=primary+8192;
    for(unsigned i=0;i<128;i++){
        bky_u8 *e=entries+i*128;if(empty(e,16))continue;
        /* Huawei's final userdata extends across the claimed backup GPT.
           Present a consistent view without changing its physical table. */
        if(bky_policy_get64(e+40)>BKY_POLICY_LAST-34){
            if(bky_policy_get64(e+32)!=3225088 ||
               !equal(e+56,(const bky_u8 *)"u\0s\0e\0r\0d\0a\0t\0a\0\0\0",18))return -2;
            bky_policy_put64(e+40,BKY_POLICY_LAST-34);
        }
        bky_u64 attributes=bky_policy_get64(e+48);
        if(selected(t,e))attributes&=~(1ULL<<60);else attributes|=1ULL<<60;
        bky_policy_put64(e+48,attributes);
    }
    bky_policy_put64(h+40,34);bky_policy_put64(h+48,BKY_POLICY_LAST-34);
    bky_policy_put32(h+88,bky_policy_crc(entries,16384));seal_gpt(h);
    copy(t+BKY_POLICY_BACKUP,entries,16384);copy(t+BKY_POLICY_BACKUP+16384,h,4096);
    bky_u8 *backup=t+BKY_POLICY_BACKUP+16384;
    bky_policy_put64(backup+24,BKY_POLICY_LAST);bky_policy_put64(backup+32,1);
    bky_policy_put64(backup+72,BKY_POLICY_LAST-4);seal_gpt(backup);
    bky_policy_put32(t+48,1);bky_policy_put32(t+188,bky_policy_header_crc(t));
    copy(t,(const bky_u8 *)"BKPT",4);bky_policy_put32(t+4,BKY_POLICY_BYTES);t[8]=1;
    copy(t+10,(const bky_u8 *)"HUAWEI",6);copy(t+16,(const bky_u8 *)"BKYUFSP ",8);
    bky_policy_put32(t+24,1);copy(t+28,(const bky_u8 *)"BKY ",4);bky_policy_put32(t+32,1);
    bky_u8 sum=0;for(unsigned i=0;i<BKY_POLICY_BYTES;i++)sum=(bky_u8)(sum+t[i]);t[9]=(bky_u8)(0-sum);
    return bky_policy_validate(t)?0:-3;
}
int bky_policy_validate(const bky_u8 *t){
    if(!config_valid(t) || !equal(t,(const bky_u8 *)"BKPT",4) ||
       bky_policy_get32(t+4)!=BKY_POLICY_BYTES || t[8]!=1 || bky_policy_get32(t+48)!=1)return 0;
    bky_u8 sum=0;for(unsigned i=0;i<BKY_POLICY_BYTES;i++)sum=(bky_u8)(sum+t[i]);if(sum)return 0;
    const bky_u8 *p=t+BKY_POLICY_PRIMARY,*b=t+BKY_POLICY_BACKUP;
    if(!gpt_header(p+4096,1,BKY_POLICY_LAST,2) || !gpt_header(b+16384,BKY_POLICY_LAST,1,BKY_POLICY_LAST-4) ||
       bky_policy_get64(p+4096+40)!=34 || bky_policy_get64(p+4096+48)!=BKY_POLICY_LAST-34 ||
       !equal(t+64,p+4096+56,16) || !equal(p+8192,b,16384) ||
       bky_policy_get32(p+4096+88)!=bky_policy_crc(p+8192,16384) ||
       bky_policy_get32(b+16384+88)!=bky_policy_get32(p+4096+88) ||
       !entries_valid(p+8192,BKY_POLICY_LAST-34) || !ranges_valid(t,p+8192))return 0;
    for(unsigned i=0;i<128;i++){
        const bky_u8 *e=p+8192+i*128;if(empty(e,16))continue;
        if(!!(bky_policy_get64(e+48)&(1ULL<<60))==!!selected(t,e))return 0;
    }
    return 1;
}
int bky_policy_read(const bky_u8 *t,bky_u64 lba,bky_u8 *out){
    if(!t || !out || lba>BKY_POLICY_LAST)return -1;
    if(lba<34){if(lba<6)copy(out,t+BKY_POLICY_PRIMARY+(bky_u32)lba*4096,4096);else zero(out,4096);return 1;}
    if(lba>BKY_POLICY_LAST-34){
        if(lba>=BKY_POLICY_LAST-4)copy(out,t+BKY_POLICY_BACKUP+(bky_u32)(lba-(BKY_POLICY_LAST-4))*4096,4096);
        else {zero(out,4096);}
        return 1;
    }return 0;
}
int bky_policy_writable(const bky_u8 *t,bky_u64 lba,bky_u32 blocks){
    if(!t || !blocks || lba<34 || lba>BKY_POLICY_LAST-34 || blocks-1>BKY_POLICY_LAST-34-lba)return 0;
    bky_u64 last=lba+blocks-1;
    for(bky_u32 i=0;i<bky_policy_get32(t+52) && i<BKY_POLICY_MAX_RANGES;i++){
        const bky_u8 *r=t+BKY_POLICY_RANGES+i*BKY_POLICY_RANGE_BYTES;
        if(bky_policy_get32(r+32)==1 && lba>=bky_policy_get64(r+16) && last<=bky_policy_get64(r+24))return 1;
    }return 0;
}
