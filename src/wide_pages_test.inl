/* The camera centres a 640 x 480 page. The software cursor and the
   buttons must never get the menu or HUD transform on top of it. */
static unsigned g_page_renders, g_page_clears;
static unsigned __fastcall page_test_width(void* driver, void* edx) { return 2560; }
static unsigned __fastcall page_test_height(void* driver, void* edx) { return 1440; }

static void __fastcall page_test_clear(void* driver, void* edx, const RECT* r, int mode, const DWORD* color) {
    CHECK(mode == 2 && *color == 0xff000000u);
    CHECK(r->top == 0 && r->bottom == 1440);
    CHECK(r->left == (g_page_clears % 2 ? 2240 : 0) && r->right == r->left + 320);
    ++g_page_clears;
}

static void __fastcall page_test_render(void* self, void* camera) {
    ++g_page_renders;
    CHECK(wide_comic_camera_scale(self) == 1);
    if (wide_aspect() == WIDE_NATIVE) {
        CHECK(wide_comic_camera_scale(camera) == 1 && g_wide_mode == WIDE_MENU);
    } else {
        CHECK(g_wide_mode == WIDE_NONE);
        float scale = wide_comic_camera_scale(camera);
        CHECK(fabsf(2560 / scale - 1920) < .001f);
        /* Centre of the 60 px Exit button in GraphicNovel.txt. */
        CHECK(fabsf((575 - 320) * 4 / scale + 1280 - 2045) < .001f);
    }
}

static WideMode g_expected_load;

static void __fastcall page_test_loading(void* self, void* camera) {
    ++g_page_renders;
    CHECK(g_wide_mode == g_expected_load);
    CHECK(wide_comic_camera_scale(camera) == 1);
    for (int tile = 254; tile <= 508; tile *= 2) {
        float x = 0, y = 0, w = (float)tile, h = w;
        wide_transform(g_wide_mode, NULL, 0, &x, &w, &y, &h);
        float sx = w / tile, sy = h / tile;
        if (g_wide_mode == WIDE_CHAPTER) {
            CHECK(x + 10 * sx <= 0 && x + 630 * sx >= 640);
            CHECK(y + 76 * sy >= 0 && y + 420 * sy < 480);
        } else {
            CHECK(x == 0 && w == tile);
        }
        if (wide_aspect() <= 16.f / 9)
            CHECK(fabsf(sx * wide_aspect() / WIDE_NATIVE - sy) < .001f);
        float nx = (float)tile, ny = nx, nw = nx, nh = nx;
        wide_transform(g_wide_mode, NULL, 0, &nx, &nw, &ny, &nh);
        CHECK(fabsf(x + w - nx) < .001f && fabsf(y + h - ny) < .001f);
        for (int i = 0; i <= 16; ++i) {
            float left = 128, filled = 24.f * i, right = left + filled, empty = 384 - filled;
            float y1 = 434, y2 = 434, h1 = 8, h2 = 8;
            wide_transform(g_wide_mode, NULL, 0, &left, &filled, &y1, &h1);
            wide_transform(g_wide_mode, NULL, 0, &right, &empty, &y2, &h2);
            CHECK(y1 == y2 && h1 == 8 && h2 == 8 && y1 + h1 <= 480);
            CHECK(fabsf(left + filled - right) < .001f && fabsf(left + right + empty - 640) < .001f);
            if (g_wide_mode == WIDE_CHAPTER)
                CHECK(y1 + h1 < y + 405 * sy || y1 > y + 420 * sy);
        }
    }
}

static void wide_pages_test(void) {
    unsigned char mode[0x178] = {0}, comic, loading;
    void* driver = mode;
    void* a = &comic;
    void* b = &loading;
    memcpy(mode + 0xb3, &a, sizeof a);
    memcpy(mode + 0x174, &b, sizeof b);
    g_page_renders = g_page_clears = 0;
    g_wide_page_driver = &driver;
    g_wide_page_width = page_test_width;
    g_wide_page_height = page_test_height;
    g_wide_page_clear = page_test_clear;
    g_wide_comic = g_wide_loading = page_test_render;
    g_wide_mode = WIDE_MENU;
    g_wide_aspect = 16.0f / 9;
    wide_comic_render(mode, a);
    CHECK(!g_wide_page_camera && g_wide_mode == WIDE_MENU);
    unsigned char* oldBase = g_base;
    g_base = image;
    const char* path = "data\\database\\levels\\autosave\\P0L0.jpg";
    const char** request = &path;
    memcpy(image + 0x4afcbc, &request, sizeof request);
    wide_loading_render(mode, b);
    CHECK(!g_wide_page_camera && g_wide_mode == WIDE_MENU);
    CHECK(g_page_renders == 2 && g_page_clears == 4);
    g_wide_loading = page_test_loading;
    const float ratios[] = {1.5f, 1.6f, 16.f / 9, 1366.f / 768, 21.f / 9};
    for (int i = 0; i < 5; ++i) {
        g_wide_aspect = ratios[i];
        path = i % 2 ? "..\\autosave\\P1L1.jpg" : "autosave/p2l4b.JPG";
        g_expected_load = WIDE_CHAPTER;
        wide_loading_render(mode, b);
        path = "data\\menu\\bitmaps\\menu_loading.tga";
        g_expected_load = WIDE_LOAD;
        wide_loading_render(mode, b);
        CHECK(!g_wide_page_camera && g_wide_mode == WIDE_MENU && g_page_clears == 4);
    }
    memset(image + 0x4afcbc, 0, sizeof request);
    g_base = oldBase;
    g_wide_aspect = WIDE_NATIVE;
    wide_comic_render(mode, a);
    g_wide_loading = page_test_render;
    wide_loading_render(mode, b);
    CHECK(g_page_renders == 14 && g_page_clears == 4);
    g_wide_mode = WIDE_NONE;
    g_wide_comic = g_wide_loading = NULL;
    g_wide_page_clear = NULL;
    g_wide_page_width = g_wide_page_height = NULL;
    g_wide_page_driver = NULL;
}
