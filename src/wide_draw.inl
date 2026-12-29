/* e2mfc builds screen quads in a 640 x 480 coordinate system. Adjust
   only the values read by executeAlways, before clipping and projection.
   The game keeps its own positions for layout, input and the next frame. */
typedef enum { WIDE_NONE, WIDE_MENU, WIDE_HUD, WIDE_LOAD, WIDE_CHAPTER } WideMode;
static WideMode g_wide_mode;
static void wide_transform(WideMode mode, void* object, int is_text,
                           float* x, float* w, float* y, float* h);

typedef unsigned char (__fastcall *WideExecute)(void*, void*);
static WideExecute g_wide_text, g_wide_sprite;

static unsigned char wide_draw(void* object, void* edx, int text, WideExecute draw) {
    /* P_Text stores scale factors, P_Sprite stores dimensions in pixels.
       The reference point is applied by the engine after scaling. */
    float* pos = (float*)((char*)object + (text ? 0x16c : 0x188));
    float* size = (float*)((char*)object + (text ? 0x174 : 0x144));
    float x = pos[0], y = pos[1], w = size[0], h = size[1];
    unsigned char result;
    __try {
        wide_transform(g_wide_mode, object, text, pos, size, pos + 1, size + 1);
        result = draw(object, edx);
    } __finally {
        pos[0] = x;
        pos[1] = y;
        size[0] = w;
        size[1] = h;
    }
    return result;
}

static unsigned char __fastcall wide_text_draw(void* self, void* edx) {
    if (g_wide_mode == WIDE_NONE) return g_wide_text(self, edx);
    return wide_draw(self, edx, 1, g_wide_text);
}

static unsigned char __fastcall wide_sprite_draw(void* self, void* edx) {
    if (g_wide_mode == WIDE_NONE) return g_wide_sprite(self, edx);
    return wide_draw(self, edx, 0, g_wide_sprite);
}

static int wide_draw_install(void) {
    HMODULE e2 = GetModuleHandleW(L"e2mfc.dll");
    if (!e2) return 0;
    unsigned char* text = (unsigned char*)GetProcAddress(e2, "?executeAlways@P_Text@@MAE_NXZ");
    unsigned char* sprite = (unsigned char*)GetProcAddress(e2, "?executeAlways@P_Sprite@@UAE_NXZ");
    /* Check the instructions that actually read the four fields in each
       class. Identical exports alone don't guarantee the same layout. */
    static const struct { int text, offset, length; unsigned char bytes[12]; } checks[] = {
        {1, 0, 9, {0x55,0x8b,0xec,0x83,0xec,0x34,0x56,0x8b,0xf1}},
        {1, 0x21c, 6, {0xd8,0x8e,0x78,1,0,0}},
        {1, 0x228, 6, {0xd8,0x8e,0x74,1,0,0}},
        {1, 0x2d2, 6, {0xd8,0x86,0x70,1,0,0}},
        {1, 0x2e5, 6, {0xd8,0x86,0x6c,1,0,0}},
        {0, 0, 11, {0x55,0x8b,0xec,0x83,0xec,0x44,0x53,0x56,0x57,0x8b,0xf1}},
        {0, 0x43f, 12, {0x8b,0x86,0x48,1,0,0,0x8b,0x96,0x44,1,0,0}},
        {0, 0x57b, 6, {0xd8,0x86,0x88,1,0,0}},
        {0, 0x596, 6, {0xd8,0x86,0x8c,1,0,0}}
    };
    if (!text || !sprite) return 0;
    for (unsigned i = 0; i < sizeof checks / sizeof *checks; ++i) {
        unsigned char bytes[12];
        unsigned char* fn = checks[i].text ? text : sprite;
        if (!rd(fn + checks[i].offset, bytes, checks[i].length) ||
            memcmp(bytes, checks[i].bytes, checks[i].length)) return 0;
    }
    return install_hook(text, (void*)wide_text_draw, (void**)&g_wide_text) &&
           install_hook(sprite, (void*)wide_sprite_draw, (void**)&g_wide_sprite);
}
