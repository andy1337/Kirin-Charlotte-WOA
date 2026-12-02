// MS-PL. Execute the actual derivative dispatcher, with memory-backed surfaces.
#define BKY_HOST_TEST 1
#include "../KMDOD/bltfuncs.cxx"
#include <vector>
#include <iostream>
#include <limits>
static size_t oracle(int rot, int w, int h, int pitch, int x, int y) {
    // Independent coordinate oracle, not the implementation's pointer helper.
    if(rot==2) return (h-x-1)*pitch+y*4;
    if(rot==3) return (h-y-1)*pitch+(w-x-1)*4;
    if(rot==4) return x*pitch+(w-y-1)*4;
    return y*pitch+x*4;
}
int main() {
    unsigned cases=0;
    for(int rot=1;rot<=4;++rot) for(int sourceRot=1;sourceRot<=4;++sourceRot) {
        const int w=7,h=5,dp=w*4+12;
        int lw=(rot==2||rot==4)?h:w, lh=(rot==2||rot==4)?w:h;
        int sw=(sourceRot==2||sourceRot==4)?lh:lw;
        int sh=(sourceRot==2||sourceRot==4)?lw:lh, sp=sw*4+20;
        std::vector<BYTE> dst(dp*h+64,0xa5), src(sp*sh+64,0x6b), expected=dst;
        for(int y=0;y<sh;++y) for(int x=0;x<sw;++x) {
            auto i=32+y*sp+x*4; src[i]=BYTE(x*7+3);src[i+1]=BYTE(y*11+5);
            src[i+2]=BYTE(x+y*9+71);src[i+3]=0; // alpha must not follow X
        }
        BLT_INFO d{dst.data()+32,UINT(dp),32,{0,0},rot,UINT(w),true,UINT(h)};
        BLT_INFO s{src.data()+32,UINT(sp),32,{0,0},sourceRot,UINT(sw),false,UINT(sh)};
        RECT rs[]={{0,0,lw,1},{1,1,lw-1,lh}}; // move-dest + dirty, partial coverage
        for(auto r:rs) for(int y=r.top;y<r.bottom;++y) for(int x=r.left;x<r.right;++x){
            auto di=32+oracle(rot,w,h,dp,x,y),si=32+oracle(sourceRot,sw,sh,sp,x,y);
            expected[di]=src[si+2];expected[di+1]=src[si+1];expected[di+2]=src[si];expected[di+3]=255;
        }
        auto originalSrc=src;
        BltBits(&d,&s,2,rs);assert(dst==expected);assert(src==originalSrc);
        auto before=dst;
        RECT invalid[]={{0,0,1,1},{-1,0,1,1}}; // reject whole batch, no partial write
        BltBits(&d,&s,2,invalid);assert(dst==before);
        invalid[1]={0,0,lw+1,lh};BltBits(&d,&s,2,invalid);assert(dst==before);
        invalid[1]={2,0,1,1};BltBits(&d,&s,2,invalid);assert(dst==before);
        s.Offset.x=std::numeric_limits<LONG>::max();BltBits(&d,&s,2,rs);assert(dst==before);
        s.Offset.x=0;s.NativeRgba=true;BltBits(&d,&s,2,rs);assert(dst==before);
        s.NativeRgba=false;d.Pitch=w*4-1;BltBits(&d,&s,2,rs);assert(dst==before);
        d.Pitch=dp;d.BitsPerPel=16;BltBits(&d,&s,2,rs);assert(dst==before);d.BitsPerPel=32;
        assert(BkyOpaqueBlack(&d));
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){auto i=32+y*dp+x*4;before[i]=before[i+1]=before[i+2]=0;before[i+3]=255;}
        assert(dst==before); // includes padding and guards
        ++cases;
    }
    // SystemDisplayWrite: dest PositionX/Y with negative source offsets.
    std::vector<BYTE> d(9*4*6,0xa5),s(3*4*2,0);
    for(size_t i=0;i<s.size();i+=4){s[i]=1;s[i+1]=2;s[i+2]=3;s[i+3]=0;}
    BLT_INFO di{d.data(),36,32,{0,0},1,9,true,6};
    BLT_INFO si{s.data(),12,32,{-4,-2},1,3,false,2};RECT r{4,2,7,4};
    auto expected=d;
    for(int y=2;y<4;++y)for(int x=4;x<7;++x){auto i=y*36+x*4;expected[i]=3;expected[i+1]=2;expected[i+2]=1;expected[i+3]=255;}
    BltBits(&di,&si,1,&r);assert(d==expected);
    // With native disabled the upstream identity copy must remain BGRX.
    di.NativeRgba=false;di.Width=3;di.Height=2;di.Pitch=12;si.Offset={0,0};r={0,0,3,2};
    BltBits(&di,&si,1,&r);assert(std::memcmp(d.data(),s.data(),s.size())==0);
    std::cout<<"PASS "<<cases<<" rotation pairs, padded/guarded surfaces, invalid batches, opaque black, system offsets, legacy BGRX\n";
}
