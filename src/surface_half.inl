/* 2:1 triangle reduction. On the halved axis the weights are 1,7,7,1;
   the other receives 1,6,1. The exact weighted sum fits 16 bits. With
   12 positive terms, the engine's float rounding error in byte units is
   below 0.001, less than one step (1/128). Only an exact half can change
   rounding. Replay those pixels in source order at the active precision. */
static DWORD surface_half_tie(const SurfaceRows* r, const BYTE* top, UINT x) {
    const UINT step = r->x, width = r->width * step;
    const UINT n = step + 2;
    const UINT first = !x ? 1 : x + 1 == r->width ? n - 1 : 0;
    __m128 rgba = _mm_setzero_ps();
    DWORD result;
    for (UINT y = 0; y < r->y + 2; ++y) {
        const DWORD* src = (const DWORD*)(top + y * r->srcPitch);
        float fy = (!y || y == r->y + 1) ? 1.f : (float)(5 + r->y);
        UINT k = first;
        for (UINT i = 0; i < n; ++i) {
            UINT sx = x * step + k - 1;
            if (sx >= width) sx = sx == width ? 0 : width - 1;
            float fx = (!k || k == n - 1) ? 1.f : (float)(5 + step);
            __m128 weight = _mm_set1_ps(fx * fy * (1.f / 128.f));
            __m128 px = surface_rgba(src[sx]);
            if (r->wide) rgba = surface_add(rgba, px, weight, kSurfaceDouble);
            else rgba = surface_add(rgba, px, weight, kSurfaceSingle);
            if (++k == n) k = 0;
        }
    }
    surface_write_bgra(&result, 1, r->format, &rgba);
    return result;
}

static __forceinline __m128i surface_weighted(__m128i outer, __m128i middle, int weight) {
    return _mm_add_epi16(outer, _mm_mullo_epi16(middle, _mm_set1_epi16((short)weight)));
}

static __forceinline void surface_vertical(__m128i* tmp, const BYTE* top, UINT pitch, UINT width, UINT step) {
    const __m128i z = _mm_setzero_si128();
    for (UINT x = 0; x < width; x += 4, top += 16) {
        __m128i a = _mm_loadu_si128((const __m128i*)top);
        __m128i b = _mm_loadu_si128((const __m128i*)(top + pitch));
        __m128i c = _mm_loadu_si128((const __m128i*)(top + (step + 1) * pitch));
        __m128i lo = _mm_unpacklo_epi8(b, z), hi = _mm_unpackhi_epi8(b, z);
        if (step == 2) {
            __m128i d = _mm_loadu_si128((const __m128i*)(top + 2 * pitch));
            lo = _mm_add_epi16(lo, _mm_unpacklo_epi8(d, z));
            hi = _mm_add_epi16(hi, _mm_unpackhi_epi8(d, z));
        }
        tmp[x/2] = surface_weighted(_mm_add_epi16(_mm_unpacklo_epi8(a,z), _mm_unpacklo_epi8(c,z)), lo, 5 + step);
        tmp[x/2+1] = surface_weighted(_mm_add_epi16(_mm_unpackhi_epi8(a,z), _mm_unpackhi_epi8(c,z)), hi, 5 + step);
    }
}

/* Reuse the float path's scratch row: two BGRA pixels per vector. Leave
   the wrapped top and bottom rows on the general filter. */
static __forceinline int surface_half_row(const SurfaceRows* r, __m128i* tmp, UINT j, UINT step) {
    const UINT width = r->width * step;
    const BYTE* top = r->src + (j * r->y - 1) * r->srcPitch;
    DWORD* dst = (DWORD*)(r->dst + j * r->dstPitch);
    const __m128i half = _mm_set1_epi16(64);
    const __m128i mask = _mm_set1_epi32(r->format == 22 ? 0x00ffffff : -1);
    const unsigned channels = r->format == 22 ? 0x3f3f : 0xffff;
    UINT tiePairs = 0;
    surface_vertical(tmp, top, r->srcPitch, width, 3 - step);
    __m128i prev = tmp[width / 2 - 1];
    for (UINT x = 0, i = 0; x < r->width; x += 2, i += step) {
        __m128i a = tmp[i], b = tmp[i + step - 1];
        __m128i next = tmp[x + 2 == r->width ? 0 : i + step];
        __m128i mid = a;
        if (step == 2) mid = _mm_add_epi16(_mm_unpacklo_epi64(a,b), _mm_unpackhi_epi64(a,b));
        __m128i left = _mm_unpacklo_epi64(_mm_srli_si128(prev,8), step == 2 ? _mm_srli_si128(a,8) : a);
        __m128i right = _mm_unpacklo_epi64(step == 2 ? b : _mm_srli_si128(b,8),next);
        __m128i sum = surface_weighted(_mm_add_epi16(left,right), mid, 5 + step);
        __m128i ties = _mm_cmpeq_epi16(_mm_and_si128(sum,_mm_set1_epi16(127)), half);
        unsigned flags = _mm_movemask_epi8(ties) & channels;
        __m128i rounded = _mm_srli_epi16(_mm_add_epi16(sum,half),7);
        __m128i value = _mm_and_si128(_mm_packus_epi16(rounded,rounded), mask);
        _mm_storel_epi64((__m128i*)(dst+x),value);
        if (flags) {
            /* Ramps and alternating stripes can hit a half at every pixel.
               In that case the full float pass is cheaper than replay. */
            if (++tiePairs > 1 + r->width / 16) return 0;
            if (flags & 255) dst[x] = surface_half_tie(r, top, x);
            if (flags >> 8) dst[x+1] = surface_half_tie(r, top, x+1);
        }
        prev = b;
    }
    return 1;
}
