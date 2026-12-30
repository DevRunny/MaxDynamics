/* Steam 1.05. P_Map::validate combines the colour and opacity images
   before either is uploaded. Both private routines use contiguous BGRA. */
static void (__fastcall *map_mask_orig)(void*, void*, DWORD*, const DWORD*, UINT, UINT);
static void (__fastcall *map_resize_orig)(void*, void*, DWORD*, const DWORD*, UINT, UINT, UINT, UINT, int);
static struct {
    unsigned masks, resizes, fallback;
    ULONGLONG maskPixels, resizePixels;
} g_map_fast;

static void map_fast_reset(void) {
    memset(&g_map_fast, 0, sizeof g_map_fast);
}

static void map_fast_report(void) {
    if (g_map_fast.masks || g_map_fast.resizes || g_map_fast.fallback)
        game_log("load #%u map mask=%u pixels=%llu resize=%u pixels=%llu fallback=%u",
            g_load_trace.serial, g_map_fast.masks, g_map_fast.maskPixels,
            g_map_fast.resizes, g_map_fast.resizePixels, g_map_fast.fallback);
}

static int map_fast_buffers(DWORD* dst, const DWORD* src, UINT w, UINT h, UINT sw, UINT sh) {
    UINT_PTR a = (UINT_PTR)dst, b = (UINT_PTR)src;
    unsigned short mode;
    unsigned csr = _mm_getcsr();
    if (!a || !b || !w || !h || !sw || !sh || w > 4096 || h > 4096 || sw > 4096 || sh > 4096 ||
        UINT_MAX - a < w * h * 4 || UINT_MAX - b < sw * sh * 4 ||
        (a < b ? b - a < w * h * 4 : a - b < sw * sh * 4)) return 0;
    /* validate sets M_FPUControl(0,0): 24-bit precision, round to nearest.
       Keep the native path when the caller uses different FP settings. */
    __asm fnstcw mode
    return (mode & 0x0f3f) == 0x003f && (csr & (_MM_ROUND_MASK | _MM_MASK_MASK)) == _MM_MASK_MASK;
}

/* Round each multiply and add to float, in the engine's R, G, B order.
   Converting to the nearest even integer matters for half-integer masks. */
static __forceinline __m128i map_mask_four(__m128i color, __m128i mask) {
    const __m128i byte = _mm_set1_epi32(255);
    __m128 r = _mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(mask, 16), byte));
    __m128 g = _mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(mask, 8), byte));
    __m128 b = _mm_cvtepi32_ps(_mm_and_si128(mask, byte));
    __m128 rg = _mm_add_ps(_mm_mul_ps(r, _mm_set1_ps(0.30f)), _mm_mul_ps(g, _mm_set1_ps(0.59f)));
    __m128i opacity = _mm_cvtps_epi32(_mm_add_ps(rg, _mm_mul_ps(b, _mm_set1_ps(0.11f))));
    return _mm_or_si128(_mm_and_si128(color, _mm_set1_epi32(0xffffff)), _mm_slli_epi32(opacity, 24));
}

static int map_mask_try(DWORD* dst, const DWORD* src, UINT w, UINT h) {
    UINT i, n = w * h;
    if (!map_fast_buffers(dst, src, w, h, w, h)) return 0;
    for (i = 0; i + 4 <= n; i += 4) {
        __m128i color = _mm_loadu_si128((const __m128i*)(dst + i));
        __m128i mask = _mm_loadu_si128((const __m128i*)(src + i));
        _mm_storeu_si128((__m128i*)(dst + i), map_mask_four(color, mask));
    }
    for (; i < n; ++i)
        dst[i] = _mm_cvtsi128_si32(map_mask_four(_mm_cvtsi32_si128(dst[i]), _mm_cvtsi32_si128(src[i])));
    return 1;
}

static __forceinline __m128i map_texels(const DWORD* row, UINT x, UINT last) {
    __m128i pair;
    if (x == last) {
        pair = _mm_cvtsi32_si128(row[x]);
        pair = _mm_unpacklo_epi32(pair, pair);
    } else pair = _mm_loadl_epi64((const __m128i*)(row + x));
    return _mm_unpacklo_epi8(pair, _mm_setzero_si128());
}

static UINT map_step(UINT src, UINT dst) {
    return _mm_cvtss_si32(_mm_div_ss(_mm_set_ss((float)(src * 256)), _mm_set_ss((float)dst)));
}

/* The engine steps by 1/256 texel and uses the upper four fractional
   bits. The largest weighted sum is 255 * 16 * 16, so unsigned shorts
   are exact. A final shift matches truncation of the positive result. */
static int map_resize_try(DWORD* dst, const DWORD* src, UINT w, UINT h, UINT sw, UINT sh, int filter) {
    UINT dx, dy, x, y;
    if (filter != 1 || !map_fast_buffers(dst, src, w, h, sw, sh)) return 0;
    dx = map_step(sw, w);
    dy = map_step(sh, h);
    /* A rounded step can put the last sample outside a non-power-of-two image. */
    if (!dx || !dy || dx * (w - 1) >= sw * 256 || dy * (h - 1) >= sh * 256) return 0;
    for (y = 0; y < h; ++y) {
        UINT iy = (y * dy) >> 8, fy = (y * dy >> 4) & 15;
        const DWORD* top = src + iy * sw;
        const DWORD* bottom = iy + 1 == sh ? top : top + sw;
        __m128i upper = _mm_set1_epi16((short)(16 - fy)), lower = _mm_set1_epi16((short)fy);
        for (x = 0; x < w; ++x) {
            UINT ix = (x * dx) >> 8, fx = (x * dx >> 4) & 15;
            __m128i a = _mm_mullo_epi16(map_texels(top, ix, sw - 1), upper);
            __m128i b = _mm_mullo_epi16(map_texels(bottom, ix, sw - 1), lower);
            __m128i columns = _mm_add_epi16(a, b);
            __m128i weights = _mm_set1_epi32((fx << 16) | (16 - fx));
            __m128i pairs = _mm_unpacklo_epi16(columns, _mm_srli_si128(columns, 8));
            __m128i channels = _mm_srli_epi32(_mm_madd_epi16(pairs, weights), 8);
            __m128i packed = _mm_packs_epi32(channels, channels);
            dst[x] = _mm_cvtsi128_si32(_mm_packus_epi16(packed, packed));
        }
        dst += w;
    }
    return 1;
}

static void __fastcall map_mask_fast(void* self, void* edx, DWORD* dst, const DWORD* src, UINT w, UINT h) {
    if (texture_active()) {
        if (map_mask_try(dst, src, w, h)) {
            ++g_map_fast.masks;
            g_map_fast.maskPixels += w * h;
            return;
        }
        ++g_map_fast.fallback;
    }
    map_mask_orig(self, edx, dst, src, w, h);
}

static void __fastcall map_resize_fast(void* self, void* edx, DWORD* dst, const DWORD* src,
                                      UINT w, UINT h, UINT sw, UINT sh, int filter) {
    if (texture_active()) {
        if (map_resize_try(dst, src, w, h, sw, sh, filter)) {
            ++g_map_fast.resizes;
            g_map_fast.resizePixels += w * h;
            return;
        }
        ++g_map_fast.fallback;
    }
    map_resize_orig(self, edx, dst, src, w, h, sw, sh, filter);
}

static void map_fast_install(HMODULE e2) {
    static const BYTE mask[] = {0x55,0x8b,0xec,0x57,0x8b,0x7d,0x10,0x0f,0xaf,0x7d,0x14,0x85,0xff,0x0f,0x86,0x9d,0,0,0};
    static const BYTE resize[] = {0x55,0x8b,0xec,0x83,0xec,0x68,0xa0};
    static const BYTE calls[] = {0x8b,0xce,0xc6,0x45,0xfc,3,0xe8,0xd5,7,0,0,0x8b,0x46,0x49,0x8b,0x4e,0x45};
    static const BYTE end[] = {0x5f,0x5e,0x5b,0x8b,0xe5,0x5d,0xc2,0x1c,0};
    static const BYTE coefficients[] = {0xae,0x47,0xe1,0x3d,0x3d,0x0a,0x17,0x3f,0x9a,0x99,0x99,0x3e,0,0,0x80,0x3b,0,0,0x80,0x43};
    void* a = inner_entry(e2, 0x20e20, mask, sizeof mask);
    void* b = inner_entry(e2, 0x20ee0, resize, sizeof resize);
    if (!a || !b || !inner_entry(e2, 0x20700, calls, sizeof calls) ||
        !inner_entry(e2, 0x213d6, end, sizeof end) ||
        !inner_entry(e2, 0x49f4c, coefficients, sizeof coefficients)) {
        game_log("load fast map unavailable");
        return;
    }
    int masked = install_hook(a, (void*)map_mask_fast, (void**)&map_mask_orig);
    int resized = install_hook(b, (void*)map_resize_fast, (void**)&map_resize_orig);
    game_log("load fast map mask=%d resize=%d", masked, resized);
}
