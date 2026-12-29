/* GraphicNovelMode draws the page, its buttons and a software cursor with
   one camera. Keep their 640 x 480 input coordinates and layout together.
   Chapter backgrounds instead fill the display using their own tile grid. */
typedef unsigned (__fastcall *WidePageSizeFn)(void*, void*);
typedef void (__fastcall *WidePageClearFn)(void*, void*, const RECT*, int, const DWORD*);
static ThisFn g_wide_comic, g_wide_loading;
static void** g_wide_page_driver;
static WidePageSizeFn g_wide_page_width, g_wide_page_height;
static WidePageClearFn g_wide_page_clear;
static void* g_wide_page_camera;

static float wide_comic_camera_scale(void* camera) {
    return camera && camera == g_wide_page_camera ? wide_aspect() * .75f : 1.0f;
}

/* Comic meshes can extend past the edges of the page. The title card
   doesn't clear the previous frame. Clear only their side margins. */
static void wide_page_margins(void* driver) {
    if (!driver) return;
    LONG width = (LONG)g_wide_page_width(driver, NULL);
    LONG height = (LONG)g_wide_page_height(driver, NULL);
    if (height <= 0 || width <= 0 || width > 65536 || height > 65536) return;
    LONG side = (3 * width - 4 * height + 3) / 6;
    if (side <= 0) return;
    const DWORD black = 0xff000000u;
    RECT left = {0, 0, side, height}, right = {width - side, 0, width, height};
    g_wide_page_clear(driver, NULL, &left, 2, &black);
    g_wide_page_clear(driver, NULL, &right, 2, &black);
}

static void wide_page_render(void* self, void* edx, ThisFn render, int cameraOffset) {
    void* camera = wide_aspect() > WIDE_NATIVE ? rd_ptr(self, cameraOffset) : NULL;
    if (!camera) {
        render(self, edx);
        return;
    }
    void* previous = g_wide_page_camera;
    WideMode old = g_wide_mode;
    __try {
        g_wide_page_camera = camera;
        g_wide_mode = WIDE_NONE;
        render(self, edx);
    } __finally {
        g_wide_mode = old;
        g_wide_page_camera = previous;
    }
    wide_page_margins(*g_wide_page_driver);
}

static void __fastcall wide_comic_render(void* self, void* edx) {
    wide_page_render(self, edx, g_wide_comic, 0xb3);
}

static WideMode wide_loading_mode(const char* path) {
    const char* file = path;
    for (const char* p = path; *p; ++p)
        if (*p == '\\' || *p == '/') file = p + 1;
    /* P0L0 is the portrait logo on black, with lettering down to row 465.
       The other PnLn[b] images are landscape chapter cards. */
    if (!_stricmp(file, "P0L0.jpg"))
        return WIDE_NONE;
    if ((file[0] == 'P' || file[0] == 'p') && file[1] >= '0' && file[1] <= '9' &&
        (file[2] == 'L' || file[2] == 'l') && file[3] >= '0' && file[3] <= '9' &&
        (!_stricmp(file + 4, ".jpg") || !_stricmp(file + 4, "b.jpg")))
        return WIDE_CHAPTER;
    return WIDE_LOAD;
}

static void wide_loading_transform(WideMode mode, int text, float* x, float* w, float* y, float* h) {
    /* Stock chapters have ten black columns on each side. Sample half
       a pixel inside the artwork. Both the title (y=76) and chapter
       caption (through y=419) must fit, including on ultrawide displays. */
    float sx = mode == WIDE_CHAPTER ? 640.0f / 619.0f : 1.0f;
    float sy = sx * fminf(wide_aspect(), 16.0f / 9.0f) / WIDE_NATIVE;
    float cy = mode == WIDE_CHAPTER ? fmaxf(240, 421.5f - 240 / sy) : 240;
    if (!text && (*w == 254 || *w == 508) && *w == *h) {
        *x = 320 + (*x - 320) * sx;
        *y = 240 + (*y - cy) * sy;
        *w *= sx;
        *h *= sy;
        return;
    }

    /* The filled and empty parts of the progress bar share an edge.
       Keep the same centre and height throughout the load. */
    float scale = WIDE_NATIVE / wide_aspect();
    *x = 320 + (*x - 320) * scale;
    *w *= scale;
    if (mode == WIDE_CHAPTER && !text) {
        float caption = 240 + (405 - cy) * sy;
        if (*y + *h > caption - 6 && *y < caption + 15 * sy + 6)
            *y = caption - 6 - *h;
    }
}

static void __fastcall wide_loading_render(void* self, void* edx) {
    if (wide_aspect() <= WIDE_NATIVE) {
        g_wide_loading(self, edx);
        return;
    }
    char path[MAX_PATH];
    read_text((const char*)rd_ptr(rd_ptr(g_base, 0x4afcbc), 0), path, sizeof path);
    WideMode mode = wide_loading_mode(path);
    if (mode == WIDE_NONE) {
        wide_page_render(self, edx, g_wide_loading, 0x174);
        return;
    }
    WideMode old = g_wide_mode;
    __try {
        g_wide_mode = mode;
        g_wide_loading(self, edx);
    } __finally {
        g_wide_mode = old;
    }
}

static int wide_pages_install(void) {
    static const unsigned char comic[] = {
        0x51,0x8b,0x91,0xb3,0,0,0,0x32,0xc0,0x88,0x44,0x24,2,0x88,0x44,0x24,1,0x88,0x44,0x24,0
    };
    static const unsigned char loading[] = {
        0x8b,0x81,0x74,1,0,0,0x8b,0x89,0x78,1,0,0,0x50,0xff,0x15,0x24,0xa5,0x7c,0,0xc3
    };
    static const unsigned char request[] = {0xa1,0xbc,0xfc,0x8a,0,0x85,0xc0,0x0f,0x84,0x64,1,0,0};
    HMODULE e2 = GetModuleHandleW(L"e2mfc.dll");
    if (!e2) return 0;
    g_wide_page_driver = (void**)GetProcAddress(e2, "?m_initializedDriver@P_Driver@@0PAV1@A");
    g_wide_page_width = (WidePageSizeFn)GetProcAddress(e2, "?getWidth@P_Driver@@QBEIXZ");
    g_wide_page_height = (WidePageSizeFn)GetProcAddress(e2, "?getHeight@P_Driver@@QBEIXZ");
    g_wide_page_clear = (WidePageClearFn)GetProcAddress(e2,
        "?clearScreen@P_Driver@@QAEXABUtagRECT@@W4ClearingMode@1@ABVG_Color@@@Z");
    if (!g_wide_page_driver || !g_wide_page_width || !g_wide_page_height || !g_wide_page_clear)
        return 0;
    void* pages = find_sig(0x9c130, comic, sizeof comic);
    void* progress = find_sig(0x1859e0, loading, sizeof loading);
    return pages && progress && find_sig(0x1828d1, request, sizeof request) &&
        install_hook(pages, (void*)wide_comic_render, (void**)&g_wide_comic) &&
        install_hook(progress, (void*)wide_loading_render, (void**)&g_wide_loading);
}
