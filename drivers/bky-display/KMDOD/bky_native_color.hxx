// BKY derivative additions. Licensed under the Microsoft Public License (MS-PL).
// Included after BLT_INFO. No allocation, MMIO, Windows-source format changes.
#ifndef BKY_NATIVE_COLOR_HXX
#define BKY_NATIVE_COLOR_HXX
inline bool BkyNativeRgbaEnabled()
{
#if defined(BKY_NATIVE_RGBA)
    return true;
#else
    return false;
#endif
}

// Width/Height describe physical storage. Rotation maps logical coordinates
// into that storage. Span is pitch*height; caller owns a mapping of that size.
inline bool BkySurfaceValid(const BLT_INFO* s)
{
    return s && s->pBits && s->BitsPerPel == 32 && s->Width && s->Height &&
        s->Width <= 0x1fffffffU && s->Height <= 0x1fffffffU &&
        s->Pitch >= s->Width * 4 &&
        static_cast<size_t>(s->Height) <= static_cast<size_t>(-1) / s->Pitch &&
        (s->Rotation == D3DKMDT_VPPR_IDENTITY ||
         s->Rotation == D3DKMDT_VPPR_ROTATE90 ||
         s->Rotation == D3DKMDT_VPPR_ROTATE180 ||
         s->Rotation == D3DKMDT_VPPR_ROTATE270);
}
inline bool BkyRectValid(const BLT_INFO* s, const RECT& r)
{
    const bool quarter = s->Rotation == D3DKMDT_VPPR_ROTATE90 ||
                         s->Rotation == D3DKMDT_VPPR_ROTATE270;
    const long long w = quarter ? s->Height : s->Width;
    const long long h = quarter ? s->Width : s->Height;
    return r.left <= r.right && r.top <= r.bottom &&
        static_cast<long long>(r.left) + s->Offset.x >= 0 &&
        static_cast<long long>(r.top) + s->Offset.y >= 0 &&
        static_cast<long long>(r.right) + s->Offset.x <= w &&
        static_cast<long long>(r.bottom) + s->Offset.y <= h;
}
inline BYTE* BkyPixel(const BLT_INFO* s, long long x, long long y)
{
    x += s->Offset.x; y += s->Offset.y;
    long long px = x, py = y;
    switch (s->Rotation) {
    case D3DKMDT_VPPR_ROTATE90: px = y; py = s->Height - 1 - x; break;
    case D3DKMDT_VPPR_ROTATE180: px = s->Width - 1 - x; py = s->Height - 1 - y; break;
    case D3DKMDT_VPPR_ROTATE270: px = s->Width - 1 - y; py = x; break;
    default: break;
    }
    return static_cast<BYTE*>(s->pBits) + static_cast<size_t>(py) * s->Pitch +
        static_cast<size_t>(px) * 4;
}
inline bool BkyValidateNative(const BLT_INFO* dst, const BLT_INFO* src,
                         UINT count, const RECT* rects)
{
    // The present source is the complete Windows image, never a native
    // framebuffer. Reject native sources instead of accidentally double-swapping.
    if (!BkySurfaceValid(dst) || !BkySurfaceValid(src) ||
        !dst->NativeRgba || src->NativeRgba || (count && !rects)) return false;
    for (UINT i = 0; i < count; ++i)
        if (!BkyRectValid(dst, rects[i]) || !BkyRectValid(src, rects[i])) return false;
    return true;
}
inline bool BkyBltNative(BLT_INFO* dst, const BLT_INFO* src,
                         UINT count, const RECT* rects)
{
    if (!BkyValidateNative(dst, src, count, rects)) return false;
    for (UINT i = 0; i < count; ++i) {
        const RECT& r = rects[i];
        for (long long y = r.top; y < r.bottom; ++y)
            for (long long x = r.left; x < r.right; ++x) {
                const BYTE* s = BkyPixel(src, x, y);
                BYTE* d = BkyPixel(dst, x, y);
                const BYTE b = s[0], g = s[1], red = s[2];
                d[0] = red; d[1] = g; d[2] = b; d[3] = 0xff;
            }
    }
    return true;
}
inline bool BkyOpaqueBlack(BLT_INFO* dst)
{
    if (!BkySurfaceValid(dst) || !dst->NativeRgba) return false;
    for (UINT y = 0; y < dst->Height; ++y)
        for (UINT x = 0; x < dst->Width; ++x) {
            BYTE* d = static_cast<BYTE*>(dst->pBits) + static_cast<size_t>(y) * dst->Pitch + x * 4;
            d[0] = d[1] = d[2] = 0; d[3] = 0xff;
        }
    return true;
}
#endif
