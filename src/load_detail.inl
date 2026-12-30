/* Breakdown of three long waits in Max Payne 1.05. R_Profile gives exact
   getMesh boundaries. The other two progress labels arrive AFTER the work,
   so keep the current interval pending until its label is known. */
enum { innerMaterials, innerRooms, innerModels, kInnerGroups };
static const char* const kInnerGroupsText[] = { "materials", "rooms", "models" };

enum {
    innerCategory, innerMaterial, innerStatic, innerPass, innerLight,
    innerKF, innerBuild, innerClone, innerRead,
    innerJpg, innerTga, innerPcx, innerDds, innerScx, innerUnknown, innerCopy,
    innerImageMap, innerFileMap, innerValidate, innerPreload, innerAvailable,
    innerAllocate, innerConvert, innerPixels, innerSurface, innerFilter,
    innerTriangles, innerVertices, kInnerOps
};
static const char* const kInnerOpText[] = {
    "category", "material", "staticMesh", "meshPass", "lightmap",
    "kfFromScript", "buildModel", "cloneModel", "bufferedRead",
    "decode.JPG", "decode.TGA", "decode.PCX", "decode.DDS", "decode.SCX", "decode.other", "copyImage",
    "mapFromImage", "mapFromFile", "validateMap", "textureMemory", "availableMemory",
    "allocateMap", "convertMap", "convertPixels", "loadSurface", "filterTexture",
    "createTriangleMesh", "allocateVertices"
};
C_ASSERT(sizeof kInnerOpText / sizeof *kInnerOpText == kInnerOps);

typedef struct {
    LONGLONG total, self, peak;
    unsigned calls;
} InnerCost;

typedef struct {
    InnerCost costs[kInnerOps];
    LONGLONG window, measured;
    ULONGLONG jpgPixels;
    unsigned jpgSizes[4]; /* by longer side: <=512, <=1024, <=2048, larger */
} InnerGroup;

typedef struct {
    InnerGroup* group;
    LONGLONG start, prior;
    unsigned serial, slice;
    int op;
} InnerTimer;

static struct {
    InnerGroup group[kInnerGroups], pending;
    unsigned slice, skipped;
    int dirty;
} g_inner;

/* Calls on the load thread are synchronous. The change in measured ticks
   since entry is exactly the time already accounted for by children.
   No pointer to a stack frame survives a thrown game exception. */
static InnerTimer inner_start(int op, LONGLONG now) {
    LoadTrace* t = &g_load_trace;
    int mesh = t->depth && t->stack[t->depth - 1].inMesh;
    InnerGroup* g = mesh ? &g_inner.group[innerModels] : &g_inner.pending;
    InnerTimer clock = {g, now, g->measured, t->serial, g_inner.slice, op};
    return clock;
}

static void inner_stop(InnerTimer clock, LONGLONG now) {
    InnerGroup* g = clock.group;
    InnerCost* cost = &g->costs[clock.op];
    LONGLONG dt = now - clock.start;
    LONGLONG self = dt - (g->measured - clock.prior);
    if (!load_active() || clock.serial != g_load_trace.serial) return;
    if ((g == &g_inner.pending && clock.slice != g_inner.slice) || self < 0 || self > dt) {
        ++g_inner.skipped;
        return;
    }
    cost->total += dt;
    cost->self += self;
    if (dt > cost->peak) cost->peak = dt;
    ++cost->calls;
    g->measured += self;
    if (g == &g_inner.pending) g_inner.dirty = 1;
}

static void inner_slice(const char* label, LONGLONG dt) {
    InnerGroup* g = NULL;
    if (!strcmp(label, "X_LEVELDB_MC_LOAD")) g = &g_inner.group[innerMaterials];
    if (!strcmp(label, "X_LRRC1")) g = &g_inner.group[innerRooms];
    ++g_inner.slice;
    if (g) g->window += dt;
    if (!g_inner.dirty) return;
    if (g) {
        int i;
        for (i = 0; i < kInnerOps; ++i) {
            InnerCost* dest = &g->costs[i];
            const InnerCost* src = &g_inner.pending.costs[i];
            dest->calls += src->calls;
            dest->total += src->total;
            dest->self += src->self;
            if (src->peak > dest->peak) dest->peak = src->peak;
        }
        for (i = 0; i < 4; ++i) g->jpgSizes[i] += g_inner.pending.jpgSizes[i];
        g->jpgPixels += g_inner.pending.jpgPixels;
        g->measured += g_inner.pending.measured;
    }
    memset(&g_inner.pending, 0, sizeof g_inner.pending);
    g_inner.dirty = 0;
}

static void inner_report(unsigned id) {
    int i, j;
    for (i = 0; i < kInnerGroups; ++i) {
        const InnerGroup* g = &g_inner.group[i];
        if (!g->window && !g->measured) continue;
        game_log("load #%u detail %s window_ms=%.3f measured_ms=%.3f remaining_ms=%.3f",
            id, kInnerGroupsText[i], load_ms(g->window), load_ms(g->measured), load_ms(g->window - g->measured));
        if (g->costs[innerJpg].calls)
            game_log("load #%u jpeg %s pixels=%llu up_to_512=%u 513_1024=%u 1025_2048=%u over_2048=%u",
                id, kInnerGroupsText[i], g->jpgPixels, g->jpgSizes[0], g->jpgSizes[1], g->jpgSizes[2], g->jpgSizes[3]);
        for (j = 0; j < kInnerOps; ++j) {
            const InnerCost* c = &g->costs[j];
            if (c->calls)
                game_log("load #%u inner %s %s self_ms=%.3f inclusive_ms=%.3f max_ms=%.3f n=%u",
                    id, kInnerGroupsText[i], kInnerOpText[j], load_ms(c->self), load_ms(c->total),
                    load_ms(c->peak), c->calls);
        }
    }
    if (g_inner.skipped) game_log("load #%u inner skipped=%u", id, g_inner.skipped);
}

/* Typed x86 forwarding. No timer, allocation or lock outside a load.
   The original functions receive their arguments and own their results. */
#define INNER_VOID(fn, op, args, pass) \
    static void (__fastcall *fn##_orig) args; \
    static void __fastcall fn args { \
        if (!load_active()) { fn##_orig pass; return; } \
        InnerTimer clock = inner_start(op, load_ticks()); \
        fn##_orig pass; \
        inner_stop(clock, load_ticks()); \
    }

#define INNER_RESULT(fn, op, type, convention, args, pass) \
    static type (convention *fn##_orig) args; \
    static type convention fn args { \
        if (!load_active()) return fn##_orig pass; \
        InnerTimer clock = inner_start(op, load_ticks()); \
        type result = fn##_orig pass; \
        inner_stop(clock, load_ticks()); \
        return result; \
    }

static int inner_format(int format) {
    switch (format) {
        case 0: return innerTga;
        case 2: return innerScx;
        case 3: return innerPcx;
        case 4: return innerJpg;
        case 5: return innerDds;
        default: return innerUnknown;
    }
}

static void jpg_material_order(void* file);
static void (__fastcall *time_category_orig)(void*, void*, void*);
static void __fastcall time_category(void* s, void* d, void* file) {
    jpg_material_order(file);
    if (!load_active()) {
        time_category_orig(s, d, file);
        return;
    }
    InnerTimer clock = inner_start(innerCategory, load_ticks());
    time_category_orig(s, d, file);
    inner_stop(clock, load_ticks());
}
INNER_VOID(time_material, innerMaterial, (void* s, void* d, void* file), (s,d,file))
INNER_RESULT(time_static, innerStatic, void*, __fastcall, (void* s, void* d, const char* name), (s,d,name))
INNER_RESULT(time_pass, innerPass, unsigned, __fastcall,
    (void* a, void* b, void* c, void* d, void* mesh, const char* name), (a,b,c,d,mesh,name))
INNER_RESULT(time_light, innerLight, void*, __fastcall, (void* s, void* d), (s,d))
/* KF2 creation and cloning take opaque 32-bit arguments on the stack. */
INNER_VOID(time_kf, innerKF, (void* s, void* d, DWORD a, DWORD b, DWORD c, DWORD e), (s,d,a,b,c,e))
INNER_VOID(time_build, innerBuild, (void* s, void* d, DWORD a, DWORD b, DWORD c, DWORD e), (s,d,a,b,c,e))
INNER_VOID(time_clone, innerClone, (void* s, void* d, DWORD a, DWORD b), (s,d,a,b))

/* Steam 1.05 stores G_Image dimensions in two adjacent, unaligned DWORDs.
   Count decoded pixels without walking image buffers or retaining assets. */
static void (__fastcall *time_image_orig)(void*, void*, int, char*, int);
static void __fastcall time_image(void* s, void* d, int fmt, char* data, int bytes) {
    if (!load_active()) {
        time_image_orig(s, d, fmt, data, bytes);
        return;
    }
    InnerTimer clock = inner_start(inner_format(fmt), load_ticks());
    time_image_orig(s, d, fmt, data, bytes);
    inner_stop(clock, load_ticks());
    unsigned wh[2];
    if (clock.op == innerJpg && load_active() && clock.serial == g_load_trace.serial &&
        clock.slice == g_inner.slice && rd((unsigned char*)s + 0x19, wh, sizeof wh) &&
        wh[0] && wh[1] && wh[0] <= 16384 && wh[1] <= 16384) {
        unsigned side = wh[0] > wh[1] ? wh[0] : wh[1];
        ++clock.group->jpgSizes[(side > 512) + (side > 1024) + (side > 2048)];
        clock.group->jpgPixels += (ULONGLONG)wh[0] * wh[1];
    }
}

static int texture_active(void);
#include "image_transfer.inl"
INNER_VOID(time_map_image, innerImageMap, (void* s, void* d, const void* rgb, const void* alpha), (s,d,rgb,alpha))
INNER_VOID(time_map_file, innerFileMap, (void* s, void* d, const char* rgb, const char* alpha), (s,d,rgb,alpha))
INNER_VOID(time_validate, innerValidate, (void* s, void* d), (s,d))
INNER_VOID(time_preload, innerPreload, (void* s, void* d), (s,d))
INNER_RESULT(time_available, innerAvailable, unsigned, __fastcall, (void* s, void* d), (s,d))
INNER_RESULT(time_allocate, innerAllocate, int, __fastcall,
    (void* s, void* d, void* map, const void* image), (s,d,map,image))
INNER_VOID(time_convert, innerConvert,
    (void* s, void* d, void* map, int lod, const void* fmt, void* data, int pitch, int w, int h),
    (s,d,map,lod,fmt,data,pitch,w,h))
INNER_VOID(time_pixels, innerPixels,
    (void* s, void* d, const void* a, void* x, int p, const void* b, void* y, int q, unsigned w, unsigned h),
    (s,d,a,x,p,b,y,q,w,h))
INNER_RESULT(time_triangles, innerTriangles, void*, __fastcall,
    (void* s, void* d, int count, void* material, const void* fmt), (s,d,count,material,fmt))
INNER_VOID(time_vertices, innerVertices, (void* s, void* d, int a, int b, unsigned char c), (s,d,a,b,c))

#undef INNER_VOID
#undef INNER_RESULT

/* Private entries are version-specific. The renderer is optional: never
   load a DLL to obtain diagnostics or guess an address in another build. */
static void* inner_entry(HMODULE module, DWORD rva, const unsigned char* sig, size_t n) {
    unsigned char got[20];
    unsigned char* p = (unsigned char*)module;
    if (!p || n > sizeof got || !rd(p + rva, got, n) || memcmp(got, sig, n)) return NULL;
    return p + rva;
}

#include "jpeg_fast.inl"
#include "surface_fast.inl"
#include "map_fast.inl"
#include "map_unload.inl"

static void inner_install(void) {
    HMODULE exe = (HMODULE)g_base;
    HMODULE gr = GetModuleHandleW(L"grphmfc.dll");
    HMODULE e2 = GetModuleHandleW(L"e2mfc.dll");
    HMODULE driver = GetModuleHandleW(L"e2_d3d8_driver_mfc.dll");
    int ready = 0, tried = 0;
    /* 1.05. Category and static mesh end before their progress messages. */
    static const unsigned char category[] = {0x55,0x8b,0xec,0x6a,0xff,0x68,0xe1,0x92,0x7a,0,0x64,0xa1,0,0,0,0};
    static const unsigned char material[] = {0x6a,0xff,0x68,0xd4,0xac,0x7a,0,0x64,0xa1,0,0,0,0,0x50,0x64,0x89};
    static const unsigned char mesh[] = {0x55,0x8b,0xec,0x6a,0xff,0x68,0x70,0x78,0x7a,0,0x64,0xa1,0,0,0,0};
    static const unsigned char pass[] = {0x6a,0xff,0x68,0xac,0x78,0x7a,0,0x64,0xa1,0,0,0,0,0x50,0x64,0x89};
    static const unsigned char light[] = {0x64,0xa1,0,0,0,0,0x6a,0xff,0x68,0xfc,0xa9,0x7a,0,0x50};
    static const unsigned char kf[] = {0x55,0x8b,0xec,0x6a,0xff,0x68,0xe0,0x17,0x7a,0,0x64,0xa1,0,0,0,0};
    static const unsigned char build[] = {0x55,0x8b,0xec,0x6a,0xff,0x68,0,0x2e,0x7a,0,0x64,0xa1,0,0,0,0};
    static const unsigned char clone[] = {0x55,0x8b,0xec,0x6a,0xff,0x68,0x10,0x2e,0x7a,0,0x64,0xa1,0,0,0,0};
    static const unsigned char surface[] = {0x55,0x8d,0x6c,0x24,0xb0,0x81,0xec,0xdc,0,0,0,0x53,0x56,0x57,0x8d,0x4d};
    static const unsigned char filter[] = {0x55,0x8b,0xec,0x83,0xec,0x2c,0x53,0x56,0x8b,0x75,8,0x57,0x33,0xff,0x3b,0xf7};
#define INNER_HOOK(fn, address) do { \
        ++tried; \
        if (install_hook((address), (void*)fn, (void**)&fn##_orig)) ++ready; \
        else game_log("load detail unavailable: " #fn); \
    } while (0)
#define INNER_EXPORT(fn, mod, name) INNER_HOOK(fn, (mod) ? (void*)GetProcAddress(mod, name) : NULL)
#define INNER_NATIVE(fn, mod, rva, sig) INNER_HOOK(fn, inner_entry(mod, rva, sig, sizeof sig))
    INNER_NATIVE(time_category, exe, 0x1cd5f0, category);
    INNER_NATIVE(time_material, exe, 0x1dc800, material);
    INNER_NATIVE(time_static, exe, 0x1a70a0, mesh);
    INNER_NATIVE(time_pass, exe, 0x1a8b90, pass);
    INNER_NATIVE(time_light, exe, 0x1db1b0, light);
    INNER_NATIVE(time_kf, exe, 0x14c8e0, kf);
    INNER_NATIVE(time_build, exe, 0x161350, build);
    INNER_NATIVE(time_clone, exe, 0x1613c0, clone);
    INNER_EXPORT(time_image, gr, "?loadBuffer@G_Image@@IAEXW4Format@1@PADH@Z");
    INNER_EXPORT(time_copy, gr, "?construct@G_Image@@QAEXABV1@@Z");
    INNER_EXPORT(time_map_image, e2, "?construct@P_Map@@QAEXPBVG_Image@@0@Z");
    INNER_EXPORT(time_map_file, e2, "?construct@P_Map@@QAEXPBD0@Z");
    INNER_EXPORT(time_validate, e2, "?validate@P_Map@@QAEXXZ");
    INNER_EXPORT(time_preload, e2, "?addToTextureMemory@P_Map@@QAEXXZ");
    INNER_EXPORT(time_available, e2, "?getAvailableTextureMemory@P_DriverCaps@@QBEIXZ");
    INNER_EXPORT(time_pixels, e2, "?convertTexture@P_Driver@@IAEXPBVP_TextureFormat@@PAXH01HII@Z");
    INNER_EXPORT(time_triangles, e2, "?createTriangleMesh@P_VirtualObject@@QAEPAVP_TriangleMesh@@HPAVP_Material@@ABVP_VertexFormat@@@Z");
    INNER_EXPORT(time_vertices, e2, "?allocate@P_TriangleMesh@@QAEXHH_N@Z");
    INNER_EXPORT(time_allocate, driver, "?DRV_allocateMap@P_D3D@@UAEHPAVP_Map@@PBVG_Image@@@Z");
    INNER_EXPORT(time_convert, driver, "?DRV_convertMap@P_D3D@@UAEXPAVP_Map@@HPBVP_TextureFormat@@PAXHHH@Z");
    INNER_NATIVE(time_surface, driver, 0x335c6, surface);
    INNER_NATIVE(time_filter, driver, 0x33ec5, filter);
#undef INNER_NATIVE
#undef INNER_EXPORT
#undef INNER_HOOK
    game_log("load detail hooks %d/%d", ready, tried);
    jpg_install(gr);
    surface_install(driver);
    map_fast_install(e2);
    map_unload_install(e2, driver);
    image_transfer_install(gr, e2);
}
