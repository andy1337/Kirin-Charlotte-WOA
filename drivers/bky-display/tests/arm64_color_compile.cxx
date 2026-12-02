// MS-PL. Freestanding ARM64 ABI compilation of the shared kernel converter.
// Not a driver and not a substitute for compiling the full WDK translation units.
using size_t = __SIZE_TYPE__;
using BYTE = unsigned char;
using UINT = unsigned int;
using LONG = int;
using BOOLEAN = bool;
constexpr int D3DKMDT_VPPR_IDENTITY=1, D3DKMDT_VPPR_ROTATE90=2,
    D3DKMDT_VPPR_ROTATE180=3, D3DKMDT_VPPR_ROTATE270=4;
struct POINT { LONG x,y; };
struct RECT { LONG left,top,right,bottom; };
struct BLT_INFO { void* pBits; UINT Pitch, BitsPerPel; POINT Offset;
    int Rotation; UINT Width; BOOLEAN NativeRgba; UINT Height; };
#include "../KMDOD/bky_native_color.hxx"
extern "C" bool BkyColorCompileProbe(BLT_INFO* dst, const BLT_INFO* src, UINT count, const RECT* rects)
{
    return BkyNativeRgbaEnabled() && BkyBltNative(dst, src, count, rects);
}
