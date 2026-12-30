/* Steam 1.05. Only the two level material call sites below pass freshly
   decoded, disposable G_Images to P_Map and immediately destroy them.
   Other callers retain ownership, including maps rebuilt from files. */
static void* inner_entry(HMODULE module, DWORD rva, const unsigned char* sig, size_t n);

#pragma pack(push, 1)
typedef struct {
    void* vtable;
    BYTE live;
    void *pixels, *aux, *bitmap, *dds;
    unsigned ddsSize, width, height;
} TransferImage;
#pragma pack(pop)
C_ASSERT(sizeof(TransferImage) == 0x21);

typedef struct {
    unsigned char* map;
    const void* src[2];
    void* pixels[2];
} ImageTransfer;

static unsigned char *g_transfer_e2, *g_transfer_gr;
static ImageTransfer* g_transfer_current;
static unsigned g_transfer_count;
static ULONGLONG g_transfer_bytes;
static void* (__fastcall *image_ctor_orig)(void*, void*, const void*, const void*);

static void image_transfer_reset(void) {
    g_transfer_count = 0;
    g_transfer_bytes = 0;
}

static void image_transfer_report(void) {
    if (g_transfer_count)
        game_log("load #%u image transfers=%u copy_bytes_saved=%llu",
            g_load_trace.serial, g_transfer_count, g_transfer_bytes);
}

static int image_plain(const void* src, TransferImage* in) {
    return src && rd(src, in, sizeof *in) && in->vtable == g_base + 0x3cbe80 &&
        in->live == 1 && in->pixels && !in->aux && !in->bitmap && !in->dds && !in->ddsSize &&
        in->width && in->height && in->width <= 4096 && in->height <= 4096;
}

/* The color and optional opacity image have separate owners. Match both
   the source and the actual embedded destination, including the call site
   in P_Map::construct. Never replace an already initialized image. */
static int image_transfer(void* dst, const void* src, const void* caller) {
    ImageTransfer* t = g_transfer_current;
    TransferImage in, out;
    int mask = caller == g_transfer_e2 + 0x1f783;
    if (!t || (!mask && caller != g_transfer_e2 + 0x1f776) ||
        dst != t->map + (mask ? 0x4d : 0x2c) || src != t->src[mask] ||
        !image_plain(src, &in) || in.pixels != t->pixels[mask] ||
        !rd(dst, &out, sizeof out) || out.vtable != g_transfer_gr + 0x1210c ||
        out.live || out.pixels || out.aux || out.bitmap || out.dds || out.ddsSize || out.width || out.height)
        return 0;

    /* Only the game heap owns this allocation. The source destructor
       accepts a null pixel pointer. Both vtables stay in place. */
    TransferImage* target = (TransferImage*)dst;
    target->live = 1;
    target->width = in.width;
    target->height = in.height;
    target->pixels = in.pixels;
    ((TransferImage*)src)->pixels = NULL;
    ++g_transfer_count;
    g_transfer_bytes += (ULONGLONG)in.width * in.height * 4;
    return 1;
}

static void (__fastcall *time_copy_orig)(void*, void*, const void*);
static void __fastcall time_copy(void* dst, void* edx, const void* src) {
    if (texture_active() && g_transfer_current && image_transfer(dst, src, _ReturnAddress())) return;
    if (!load_active()) {
        time_copy_orig(dst, edx, src);
        return;
    }
    InnerTimer clock = inner_start(innerCopy, load_ticks());
    time_copy_orig(dst, edx, src);
    inner_stop(clock, load_ticks());
}

/* A map built from a caller-owned image has exactly the same nested
   calls in e2mfc. Establish provenance at the outermost constructor. */
static void* image_transfer_map(void* map, void* edx, const void* rgb,
                                const void* alpha, const void* caller) {
    ImageTransfer t;
    TransferImage color, mask;
    void* result;
    if (!texture_active() || g_transfer_current || !map ||
        caller != g_base + (alpha ? 0x1dc457 : 0x1dc4ef) || !image_plain(rgb, &color) ||
        (alpha && (!image_plain(alpha, &mask) || color.pixels == mask.pixels)))
        return image_ctor_orig(map, edx, rgb, alpha);
    t.map = (unsigned char*)map;
    t.src[0] = rgb;
    t.src[1] = alpha;
    t.pixels[0] = color.pixels;
    t.pixels[1] = alpha ? mask.pixels : NULL;
    g_transfer_current = &t;
    __try {
        result = image_ctor_orig(map, edx, rgb, alpha);
    } __finally {
        g_transfer_current = NULL;
    }
    return result;
}

static void* __fastcall image_ctor(void* map, void* edx, const void* rgb, const void* alpha) {
    return image_transfer_map(map, edx, rgb, alpha, _ReturnAddress());
}

static void image_transfer_install(HMODULE gr, HMODULE e2) {
    static const BYTE map[] = {0x6a,0xff,0x68};
    static const BYTE temporary[] = {0x8b,0xce,0xff,0x15,0xd8,0xa8,0x7c,0,
        0xc7,6,0x80,0xbe,0x7c,0,0x8b,0xc6};
    static const BYTE release[] = {0x8b,0x4c,0x24,4,0x85,0xc9,0x74,0x0d,0x8b,1,0x6a,1,0xff,0x10};
    static const BYTE pair[] = {0x53,0x57,0x8b,0xc8,0xff,0x15,0x8c,0xa4,0x7c,0};
    static const BYTE single[] = {0x6a,0,0x57,0x8b,0xc8,0xff,0x15,0x8c,0xa4,0x7c,0};
    static const BYTE releasePair[] = {0x57,0x89,0x75,0x2d,0xe8,0x4f,0x67,1,0,
        0x8b,0x4c,0x24,0x5c,0x53,0xe8,0x45,0x67,1,0};
    static const BYTE releaseOne[] = {0x57,0x8b,0xcb,0x89,0x75,0x2d,0xe8,0xb9,0x66,1,0};
    static const BYTE copy[] = {0x52,0x8d,0x4e,0x2c,0xff,0xd3,0x8b,0x45,0x0c,0x3b,
        0xc7,0x74,0x10,0x50,0x8d,0x4e,0x4d,0xff,0xd3};
    static const BYTE reset[] = {0x33,0xc0,0x88,0x41,4,0x89,0x41,5,0x89,0x41,0x0d,0x89,0x41,9};
    void* ctor = e2 ? (void*)GetProcAddress(e2, "??0P_Map@@QAE@PBVG_Image@@0@Z") : NULL;
    if (!gr || !ctor || !time_copy_orig || !g_base ||
        ctor != inner_entry(e2, 0x1f100, map, sizeof map) ||
        !inner_entry(e2, 0x1f770, copy, sizeof copy) ||
        !inner_entry(gr, 0x2d90, reset, sizeof reset) ||
        (void*)GetProcAddress(gr, "?construct@G_Image@@QAEXABV1@@Z") != (BYTE*)gr + 0x2c60 ||
        !find_sig(0x200a69, temporary, sizeof temporary) || !find_sig(0x1f2bf0, release, sizeof release) ||
        !find_sig(0x1dc44d, pair, sizeof pair) || !find_sig(0x1dc4e4, single, sizeof single) ||
        !find_sig(0x1dc498, releasePair, sizeof releasePair) ||
        !find_sig(0x1dc52c, releaseOne, sizeof releaseOne)) {
        game_log("load image transfer unavailable");
        return;
    }
    g_transfer_gr = (unsigned char*)gr;
    g_transfer_e2 = (unsigned char*)e2;
    int enabled = install_hook(ctor, (void*)image_ctor, (void**)&image_ctor_orig);
    game_log("load image transfer %d", enabled);
}
