// Host-only ABI shim for compiling the actual derivative bltfuncs.cxx.
// MS-PL; not a replacement for Windows SDK/WDK headers in the driver build.
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cassert>
using BYTE=uint8_t; using UCHAR=uint8_t; using WORD=uint16_t;
using UINT=uint32_t; using UINT32=uint32_t; using UINT16=uint16_t;
using ULONG=uint32_t; using LONG=int32_t; using BOOLEAN=bool;
#define FALSE false
#define VOID void
#define CONST const
#define _In_
#define _Out_
#define _In_reads_(n)
#define NT_ASSERT assert
#define BDD_LOG_ASSERTION1(...) assert(false)
#define BDD_LOG_ERROR2(...) ((void)0)
#define RtlCopyMemory std::memcpy
#define BITS_PER_BYTE 8
#define __try try
#define __except(x) catch (...)
#define EXCEPTION_EXECUTE_HANDLER 1
constexpr int D3DKMDT_VPPR_IDENTITY=1, D3DKMDT_VPPR_ROTATE90=2,
    D3DKMDT_VPPR_ROTATE180=3, D3DKMDT_VPPR_ROTATE270=4;
struct POINT { LONG x,y; };
struct RECT { LONG left,top,right,bottom; };
struct BLT_INFO { void* pBits; UINT Pitch, BitsPerPel; POINT Offset;
    int Rotation; UINT Width; BOOLEAN NativeRgba; UINT Height; };
#include "../KMDOD/bky_native_color.hxx"
