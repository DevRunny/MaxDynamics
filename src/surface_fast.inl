/* Max Payne 1.05's D3DX blitter has already locked the surface and
   validated the codecs here. Leave lock handling, unsupported filters
   and error paths with D3DX. */
#include <limits.h>
#include <malloc.h>
#include <stddef.h>

typedef struct {
    void** methods;
    DWORD format, kind, packed, key;
    DWORD reserved;
    BYTE* bits;
    BYTE state[0x1048 - 0x1c];
    UINT pitch, slicePitch, width, height, depth;
} SurfaceCodec;
C_ASSERT(offsetof(SurfaceCodec, bits) == 0x18);
C_ASSERT(offsetof(SurfaceCodec, width) == 0x1050);

typedef struct {
    SurfaceCodec *src, *dst;
    DWORD filter;
} SurfaceBlit;
typedef void (__fastcall *SurfaceWrite)(SurfaceCodec*, void*, UINT, UINT, const __m128*);
static HRESULT (__fastcall *surface_original)(SurfaceBlit*, void*);

typedef struct {
    UINT w, h, dw, dh, format, filter, calls, fast;
} SurfaceCount;

static struct {
    SurfaceCount rows[48];
    unsigned count, other, parallel, helpers, workerRows, totalRows;
    LONGLONG upload, mip, uploadBlit, mipBlit, copy, half, box, otherBlit;
    unsigned inMip, halfCalls, boxCalls;
} g_surface;

static void surface_reset(void) {
    memset(&g_surface, 0, sizeof g_surface);
}

/* FilterTexture calls LoadSurfaceFromMemory for individual mip levels.
   Count the whole mip chain once and keep it separate from base uploads.
   The dispatch timer covers codec setup and all native fallback filters.
   Outside dispatch remain locking, unlocking and surface management. */
static HRESULT (WINAPI *time_surface_orig)(void*, void*, const RECT*, const void*, DWORD, UINT, void*,
                                          const RECT*, DWORD, DWORD);
static HRESULT WINAPI time_surface(void* dst, void* pal, const RECT* rect, const void* src, DWORD fmt,
                                   UINT pitch, void* colors, const RECT* area, DWORD filter, DWORD key) {
    if (!load_active()) return time_surface_orig(dst,pal,rect,src,fmt,pitch,colors,area,filter,key);
    InnerTimer clock = inner_start(innerSurface, load_ticks());
    HRESULT hr = time_surface_orig(dst,pal,rect,src,fmt,pitch,colors,area,filter,key);
    LONGLONG end = load_ticks();
    if (!g_surface.inMip) g_surface.upload += end - clock.start;
    inner_stop(clock, end);
    return hr;
}

static HRESULT (WINAPI *time_filter_orig)(void*, const void*, UINT, DWORD);
static HRESULT WINAPI time_filter(void* texture, const void* palette, UINT level, DWORD filter) {
    if (!load_active()) return time_filter_orig(texture, palette, level, filter);
    InnerTimer clock = inner_start(innerFilter, load_ticks());
    HRESULT hr;
    ++g_surface.inMip;
    __try {
        hr = time_filter_orig(texture, palette, level, filter);
    } __finally {
        --g_surface.inMip;
    }
    LONGLONG end = load_ticks();
    if (!g_surface.inMip) g_surface.mip += end - clock.start;
    inner_stop(clock, end);
    return hr;
}

static HRESULT (__fastcall *surface_dispatch_orig)(SurfaceBlit*, void*, void*, void*, DWORD);
static HRESULT __fastcall surface_dispatch(SurfaceBlit* op, void* edx, void* dst, void* src, DWORD filter) {
    if (!load_active() || !texture_active()) return surface_dispatch_orig(op, edx, dst, src, filter);
    LONGLONG start = load_ticks();
    HRESULT hr = surface_dispatch_orig(op, edx, dst, src, filter);
    LONGLONG dt = load_ticks() - start;
    if (g_surface.inMip) g_surface.mipBlit += dt;
    else g_surface.uploadBlit += dt;
    return hr;
}

static void surface_count(const SurfaceBlit* op, int fast) {
    const SurfaceCodec *s = op->src, *d = op->dst;
    unsigned i;
    for (i = 0; i < g_surface.count; ++i) {
        SurfaceCount* row = &g_surface.rows[i];
        if (row->w == s->width && row->h == s->height && row->dw == d->width && row->dh == d->height &&
            row->format == d->format && row->filter == op->filter) {
            ++row->calls;
            row->fast += fast;
            return;
        }
    }
    if (i < _countof(g_surface.rows)) {
        SurfaceCount row = {s->width, s->height, d->width, d->height, d->format, op->filter, 1, fast};
        g_surface.rows[g_surface.count++] = row;
    } else ++g_surface.other;
}

static void surface_report(void) {
    unsigned i;
    game_log("load #%u D3DX upload_ms=%.3f upload_blit_ms=%.3f mip_ms=%.3f mip_blit_ms=%.3f",
        g_load_trace.serial, load_ms(g_surface.upload), load_ms(g_surface.uploadBlit),
        load_ms(g_surface.mip), load_ms(g_surface.mipBlit));
    game_log("load #%u blit half=%u half_ms=%.3f box=%u box_ms=%.3f copy_ms=%.3f other_fast_ms=%.3f",
        g_load_trace.serial, g_surface.halfCalls, load_ms(g_surface.half), g_surface.boxCalls,
        load_ms(g_surface.box), load_ms(g_surface.copy), load_ms(g_surface.otherBlit));
    if (g_surface.parallel)
        game_log("load #%u surface pool helpers=%u submitted=%u worker_rows=%u total_rows=%u",
            g_load_trace.serial, g_surface.helpers, g_surface.parallel, g_surface.workerRows, g_surface.totalRows);
    for (i = 0; i < g_surface.count; ++i) {
        const SurfaceCount* r = &g_surface.rows[i];
        game_log("load #%u surface BGRA8 %ux%u->%ux%u format=%u filter=%u fast=%u n=%u",
            g_load_trace.serial, r->w, r->h, r->dw, r->dh, r->format, r->filter, r->fast, r->calls);
    }
    if (g_surface.other)
        game_log("load #%u surface other=%u", g_load_trace.serial, g_surface.other);
}

static __forceinline __m128 surface_rgba(DWORD bgra) {
    __m128i px = _mm_cvtsi32_si128((int)bgra);
    px = _mm_unpacklo_epi8(px, _mm_setzero_si128());
    px = _mm_unpacklo_epi16(px, _mm_setzero_si128());
    px = _mm_shuffle_epi32(px, _MM_SHUFFLE(3,0,1,2));
    return _mm_mul_ps(_mm_cvtepi32_ps(px), _mm_set1_ps(1.0f / 255.0f));
}

enum { kSurfaceSingle, kSurfaceDouble, kSurfaceFma };
static int g_surface_fma;

static int surface_has_fma(void) {
    int cpu[4];
    __cpuid(cpu, 1);
    /* Require OSXSAVE, AVX, FMA3 and enabled XMM/YMM state. */
    return (cpu[2] & 0x18001000) == 0x18001000 && (_xgetbv(0) & 6) == 6;
}

/* D3DX stores a float after each x87 multiply-add. The wider x87 modes
   round only once here. Our 8-bit inputs and power-of-two filter weights
   fit the exact intermediate sum in 48 bits, so FMA and double agree. */

static __forceinline __m128 surface_add(__m128 sum, __m128 px, __m128 weight, int precision) {
    __m128d w, lo, hi;
    if (precision == kSurfaceFma) return _mm_fmadd_ps(px, weight, sum);
    if (precision == kSurfaceSingle) return _mm_add_ps(sum, _mm_mul_ps(px, weight));
    w = _mm_cvtps_pd(weight);
    lo = _mm_add_pd(_mm_cvtps_pd(sum), _mm_mul_pd(_mm_cvtps_pd(px), w));
    hi = _mm_add_pd(_mm_cvtps_pd(_mm_movehl_ps(sum, sum)), _mm_mul_pd(_mm_cvtps_pd(_mm_movehl_ps(px, px)), w));
    return _mm_movelh_ps(_mm_cvtpd_ps(lo), _mm_cvtpd_ps(hi));
}

/* For exact power-of-two reductions the triangle filter assigns 7/8 of
   either edge sample to its own block and 1/8 to its wrapped neighbour. */
static __forceinline void surface_accumulate_impl(__m128* row, UINT width, const DWORD* src,
                                                  UINT step, float weight, int precision) {
    const __m128 edge = _mm_set1_ps(weight * 0.125f);
    const __m128 own = _mm_set1_ps(weight * 0.875f);
    const __m128 full = _mm_set1_ps(weight);
    /* A power-of-two weight is exact at either precision. */
    const int fractional = (_mm_cvtsi128_si32(_mm_castps_si128(full)) & 0x7fffff) ? precision : kSurfaceSingle;
    UINT x, i;
    /* Even an unchanged axis receives the wrapped 1/8, 6/8, 1/8 filter. */
    if (step == 1) {
        const __m128 mid = _mm_set1_ps(weight * 0.75f);
        for (x = 0; x < width; ++x) {
            UINT left = x ? x - 1 : width - 1, right = x + 1 == width ? 0 : x + 1;
            __m128 px = surface_rgba(src[x]);
            row[left] = surface_add(row[left], px, edge, fractional);
            row[x] = surface_add(row[x], px, mid, precision);
            row[right] = surface_add(row[right], px, edge, fractional);
        }
        return;
    }
    for (x = 0; x < width; ++x, src += step) {
        UINT left = x ? x - 1 : width - 1, right = x + 1 == width ? 0 : x + 1;
        __m128 first = surface_rgba(src[0]), last = surface_rgba(src[step - 1]);
        __m128 value = surface_add(row[x], first, own, precision);
        row[left] = surface_add(row[left], first, edge, fractional);
        for (i = 1; i < step - 1; ++i)
            value = surface_add(value, surface_rgba(src[i]), full, fractional);
        row[x] = surface_add(value, last, own, precision);
        row[right] = surface_add(row[right], last, edge, fractional);
    }
}

/* D3DX multiplies nonnegative channels by 255, adds half and truncates
   towards zero. Double keeps the multiplication and addition exact until
   the final conversion, including channels just below a half-integer. */
static void surface_write_bgra(DWORD* dst, UINT width, UINT format, const __m128* row) {
    const __m128d scale = _mm_set1_pd(255.0), bias = _mm_set1_pd(0.5);
    const DWORD mask = format == 22 ? 0x00ffffff : 0xffffffff;
    UINT x;
    for (x = 0; x < width; ++x) {
        __m128 rgba = row[x];
        __m128d rg = _mm_cvtps_pd(rgba);
        __m128d ba = _mm_cvtps_pd(_mm_movehl_ps(rgba, rgba));
        __m128i lo = _mm_cvttpd_epi32(_mm_add_pd(_mm_mul_pd(rg, scale), bias));
        __m128i hi = _mm_cvttpd_epi32(_mm_add_pd(_mm_mul_pd(ba, scale), bias));
        __m128i packed = _mm_shuffle_epi32(_mm_unpacklo_epi64(lo, hi), _MM_SHUFFLE(3,0,1,2));
        packed = _mm_packs_epi32(packed, packed);
        dst[x] = _mm_cvtsi128_si32(_mm_packus_epi16(packed, packed)) & mask;
    }
}

/* Keep FMA instructions out of the SSE2 fallback. */
static __declspec(noinline) void surface_fma_row(__m128* row, UINT width, const DWORD* src, UINT step, float weight) {
    surface_accumulate_impl(row, width, src, step, weight, kSurfaceFma);
}

static void surface_accumulate(__m128* row, UINT width, const DWORD* src, UINT step, float weight, int wide) {
    if (!wide) surface_accumulate_impl(row, width, src, step, weight, kSurfaceSingle);
    else if (g_surface_fma) surface_fma_row(row, width, src, step, weight);
    else surface_accumulate_impl(row, width, src, step, weight, kSurfaceDouble);
}

/* A worker sees only pixel buffers and the filter parameters captured
   after LockRect. No game objects, device calls or worker-side allocation. */
typedef struct {
    const BYTE* src;
    BYTE* dst;
    UINT srcPitch, dstPitch, width, height, x, y, format;
    float weight, center;
    int wide;
} SurfaceRows;

static void surface_filter_row(const SurfaceRows* r, __m128* row, UINT j) {
    UINT start = j * r->y, end = start + r->y, k;
    UINT height = r->height * r->y;
    const float edge = r->weight * 0.125f;
    memset(row, 0, sizeof(*row) * r->width);
    /* Wrap both edges, still reading source rows in ascending order. */
    if (end == height)
        surface_accumulate(row, r->width, (const DWORD*)r->src, r->x, edge, r->wide);
    if (start)
        surface_accumulate(row, r->width, (const DWORD*)(r->src + (start - 1) * r->srcPitch), r->x, edge, r->wide);
    for (k = start; k < end; ++k)
        surface_accumulate(row, r->width, (const DWORD*)(r->src + k * r->srcPitch), r->x,
            k == start || k + 1 == end ? r->center : r->weight, r->wide);
    if (end < height)
        surface_accumulate(row, r->width, (const DWORD*)(r->src + end * r->srcPitch), r->x, edge, r->wide);
    if (!start)
        surface_accumulate(row, r->width, (const DWORD*)(r->src + (height - 1) * r->srcPitch), r->x, edge, r->wide);
}

#include "surface_half.inl"

static void surface_draw_rows(const SurfaceRows* r, __m128* row, UINT first, UINT end) {
    int half = r->x + r->y == 3 && !(r->width & 3);
    for (UINT j = first; j < end; ++j) {
        if (half && j && j + 1 < r->height) {
            if (r->x == 2) half = surface_half_row(r, (__m128i*)row, j, 2);
            else half = surface_half_row(r, (__m128i*)row, j, 1);
            if (half) continue;
        }
        surface_filter_row(r, row, j);
        surface_write_bgra((DWORD*)(r->dst + j * r->dstPitch), r->width, r->format, row);
    }
}

enum { surfaceMaxWorkers = 3, surfaceMinPixels = 128 * 1024 };
typedef struct {
    SurfaceRows rows;
    __m128* scratch;
    UINT stride, chunk;
    volatile LONG next, slot;
} SurfaceBatch;

/* Only the load thread submits work. One work object serves the whole
   load, with at most three outstanding callbacks per locked surface. */
static struct {
    PTP_WORK work;
    UINT count;
    int tried;
    SurfaceBatch batch;
} g_surface_pool;

static UINT surface_claim_rows(SurfaceBatch* b, __m128* row) {
    UINT done = 0;
    for (;;) {
        UINT first = (UINT)InterlockedExchangeAdd(&b->next, (LONG)b->chunk);
        if (first >= b->rows.height) return done;
        UINT end = first + b->chunk;
        if (end > b->rows.height) end = b->rows.height;
        surface_draw_rows(&b->rows, row, first, end);
        done += end - first;
    }
}

static void CALLBACK surface_worker(PTP_CALLBACK_INSTANCE instance, void* context, PTP_WORK work) {
    SurfaceBatch* b = (SurfaceBatch*)context;
    UINT slot = (UINT)InterlockedIncrement(&b->slot);
    unsigned saved = _mm_getcsr();
    _mm_setcsr(0x1f80); /* nearest, with floating-point exceptions masked */
    surface_claim_rows(b, b->scratch + slot * b->stride);
    _mm_sfence();
    _mm_setcsr(saved);
}

static void surface_workers_stop(void) {
    if (g_surface_pool.work) {
        WaitForThreadpoolWorkCallbacks(g_surface_pool.work, TRUE);
        CloseThreadpoolWork(g_surface_pool.work);
    }
    memset(&g_surface_pool, 0, sizeof g_surface_pool);
}

static int surface_parallel(const SurfaceRows* r) {
    SurfaceBatch* b = &g_surface_pool.batch;
    UINT done;
    if (r->width * r->height < surfaceMinPixels || r->height < 16) return 0;
    if (!g_surface_pool.tried) {
        SYSTEM_INFO sys;
        GetSystemInfo(&sys);
        g_surface_pool.tried = 1;
        if (sys.dwNumberOfProcessors > 1) {
            g_surface_pool.count = sys.dwNumberOfProcessors - 1;
            if (g_surface_pool.count > surfaceMaxWorkers) g_surface_pool.count = surfaceMaxWorkers;
            g_surface_pool.work = CreateThreadpoolWork(surface_worker, b, NULL);
        }
    }
    if (!g_surface_pool.work || b->scratch) return 0;
    b->stride = (r->width + 3u) & ~3u;
    b->scratch = (__m128*)_aligned_malloc(sizeof(*b->scratch) * b->stride * (g_surface_pool.count + 1), 64);
    if (!b->scratch) return 0;
    b->rows = *r;
    b->chunk = 16384 / r->width;
    b->next = (LONG)b->chunk;
    b->slot = 0;
    __try {
        for (UINT i = 0; i < g_surface_pool.count; ++i) SubmitThreadpoolWork(g_surface_pool.work);
        /* Reserve the first strip for the caller. Even if the system pool
           is busy the caller can drain every remaining strip itself. */
        surface_draw_rows(r, b->scratch, 0, b->chunk);
        done = b->chunk + surface_claim_rows(b, b->scratch);
    } __finally {
        /* Cancel unstarted callbacks and join every reader before unlock. */
        WaitForThreadpoolWorkCallbacks(g_surface_pool.work, TRUE);
        _aligned_free(b->scratch);
        memset(b, 0, sizeof *b);
    }
    ++g_surface.parallel;
    g_surface.helpers = g_surface_pool.count;
    g_surface.workerRows += r->height - done;
    g_surface.totalRows += r->height;
    return 1;
}

static int surface_reduce(const SurfaceCodec* s, SurfaceCodec* d, int wide) {
    UINT x = s->width / d->width, y = s->height / d->height;
    int direct = d->format == 21 || d->format == 22;
    SurfaceRows rows = {s->bits, d->bits, s->pitch, d->pitch, d->width, d->height, x, y, d->format};
    __m128* row;
    if ((x == 1 && y == 1) || (x == 1 && d->width < 3) || (y == 1 && d->height < 3) ||
        x > 32 || y > 32 || (x & (x - 1)) || (y & (y - 1)) ||
        x * d->width != s->width || y * d->height != s->height) return 0;
    rows.wide = wide;
    rows.weight = 1.0f / (float)(x * y);
    rows.center = rows.weight * (y == 1 ? 0.75f : 0.875f);
    if (direct && surface_parallel(&rows)) return 1;
    row = (__m128*)_aligned_malloc(sizeof(*row) * d->width, 16);
    if (!row) return 0;
    if (direct) surface_draw_rows(&rows, row, 0, d->height);
    else {
        SurfaceWrite write = (SurfaceWrite)d->methods[2];
        for (UINT j = 0; j < d->height; ++j) {
            surface_filter_row(&rows, row, j);
            write(d, NULL, j, 0, row);
        }
    }
    _aligned_free(row);
    return 1;
}

/* The 1.05 driver requests D3DX_FILTER_BOX for successive mip levels.
   Each output byte is (a+b+c+d+2)/4. Average all four at once, as two
   successive rounded averages can differ by one. */
static int surface_box(const SurfaceCodec* s, SurfaceCodec* d) {
    if (s->format != d->format || (s->format != 21 && s->format != 22) ||
        s->width != 2 * d->width || s->height != 2 * d->height ||
        (d->width & (d->width - 1)) || (d->height & (d->height - 1))) return 0;
    const __m128i mask = _mm_set1_epi32(d->format == 22 ? 0x00ffffff : -1);
    const __m128i z = _mm_setzero_si128();
    for (UINT y = 0; y < d->height; ++y) {
        const BYTE* src = s->bits + y * 2 * s->pitch;
        BYTE* dst = d->bits + y * d->pitch;
        for (UINT x = 0; x < d->width; x += 2, src += 16) {
            __m128i a = _mm_loadu_si128((const __m128i*)src);
            __m128i b = _mm_loadu_si128((const __m128i*)(src + s->pitch));
            __m128i lo = _mm_add_epi16(_mm_unpacklo_epi8(a,z),_mm_unpacklo_epi8(b,z));
            __m128i hi = _mm_add_epi16(_mm_unpackhi_epi8(a,z),_mm_unpackhi_epi8(b,z));
            __m128i sum = _mm_add_epi16(_mm_unpacklo_epi64(lo,hi),_mm_unpackhi_epi64(lo,hi));
            __m128i avg = _mm_srli_epi16(_mm_add_epi16(sum,_mm_set1_epi16(2)),2);
            _mm_storel_epi64((__m128i*)(dst + x * 4), _mm_and_si128(_mm_packus_epi16(avg,avg),mask));
        }
    }
    return 1;
}

static int surface_try(const SurfaceBlit* op) {
    SurfaceCodec *s = op->src, *d = op->dst;
    UINT_PTR from = (UINT_PTR)s->bits, to = (UINT_PTR)d->bits;
    unsigned short mode;
    if ((s->format != 21 && !(op->filter == 5 && s->format == 22)) || s->key ||
        s->kind != 1 || d->kind != 1 || s->depth != 1 || d->depth != 1 ||
        !from || !to || d->format < 20 || d->format > 26 ||
        d->width < 2 || d->height < 2 || s->width > 16384 || s->height > 16384 ||
        d->width > s->width || d->height > s->height || s->pitch < 4 * s->width ||
        d->pitch < d->width * (d->format == 20 ? 3u : d->format <= 22 ? 4u : 2u) ||
        s->pitch > (UINT_MAX - from) / s->height || d->pitch > (UINT_MAX - to) / d->height ||
        (from < to ? to - from < s->pitch * s->height : from - to < d->pitch * d->height)) return 0;
    __asm fnstcw mode
    if ((mode & 0xc00) || (mode & 0x300) == 0x100 || (_mm_getcsr() & _MM_ROUND_MASK)) return 0;
    if (op->filter == 5) return surface_box(s,d);
    if (op->filter == 4) return surface_reduce(s, d, (mode & 0x300) != 0);

    /* A8R8G8B8 -> X8R8G8B8 zeroes the unused byte. D3DX already uses
       memcpy when the two formats match. */
    if (op->filter == 1 && d->format == 22 && s->width == d->width && s->height == d->height) {
        UINT x, y;
        for (y = 0; y < d->height; ++y) {
            const DWORD* src = (const DWORD*)(s->bits + y * s->pitch);
            DWORD* dst = (DWORD*)(d->bits + y * d->pitch);
            for (x = 0; x + 4 <= d->width; x += 4) {
                __m128i pixels = _mm_loadu_si128((const __m128i*)(src + x));
                _mm_storeu_si128((__m128i*)(dst + x), _mm_and_si128(pixels, _mm_set1_epi32(0xffffff)));
            }
            for (; x < d->width; ++x) dst[x] = src[x] & 0xffffff;
        }
        return 1;
    }
    return 0;
}

static HRESULT __fastcall surface_fast(SurfaceBlit* op, void* edx) {
    if (!texture_active()) return surface_original(op, edx);
    int candidate = op->src->format == 21 && (op->filter == 1 || op->filter == 4);
    if (!candidate && op->filter != 5) return surface_original(op, edx);
    int measure = load_active();
    LONGLONG start = measure ? load_ticks() : 0;
    int fast = surface_try(op);
    if (measure && fast) {
        LONGLONG dt = load_ticks() - start;
        if (op->filter == 5) {
            ++g_surface.boxCalls;
            g_surface.box += dt;
        }
        else if (op->filter == 1) g_surface.copy += dt;
        else if ((op->dst->format == 21 || op->dst->format == 22) && !(op->dst->width & 3) &&
                 op->dst->height > 2 && op->src->width / op->dst->width + op->src->height / op->dst->height == 3) {
            ++g_surface.halfCalls;
            g_surface.half += dt;
        } else g_surface.otherBlit += dt;
    }
    if (measure && candidate) surface_count(op, fast);
    return fast ? S_OK : surface_original(op, edx);
}

static void surface_install(HMODULE driver) {
    static const BYTE dispatch[] = {0x8b,0x44,0x24,0x0c,0x56,0x8b,0xf1,0x83,0x66,4,0,0x83,0x26,0,0x8b,0xc8};
    static const unsigned char blit[] = {0x55,0x8b,0xec,0x83,0xec,0x10,0x53,0x8b,0xd9,0x8b,0x43,4,0x8b,0x0b,0x8b,0x50,4,0x3b,0x51,4};
    void* fn = inner_entry(driver, 0x3a7d5, blit, sizeof blit);
    g_surface_fma = surface_has_fma();
    if (!fn || !install_hook(fn, (void*)surface_fast, (void**)&surface_original))
        game_log("load fast surface unavailable");
    fn = inner_entry(driver, 0x3be51, dispatch, sizeof dispatch);
    if (!fn || !install_hook(fn, (void*)surface_dispatch, (void**)&surface_dispatch_orig))
        game_log("load surface dispatch timing unavailable");
}
