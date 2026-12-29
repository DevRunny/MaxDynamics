static void __fastcall wide_test_menu_mouse(void* page, void* edx, const float* p,
                                            unsigned pressed, unsigned held) {
    float* original = (float*)page;
    CHECK(fabsf(p[0] - original[0]) < .001f && p[1] == original[1]);
    CHECK(pressed == 1 && held == 2);
    original[2] += 1;
}

static unsigned char __fastcall wide_test_menu_text(void* object, void* edx) {
    float* text = (float*)object;
    CHECK(text[0x16c/4] == 206 && text[0x170/4] == 265);
    CHECK(text[0x174/4] == .75f && text[0x178/4] == 1);
    return 1;
}

static void wide_menu_test(void) {
    static const float aspects[] = { WIDE_NATIVE, 1.6f, 16.f/9, 21.f/9, 32.f/9 };
    WideMenuMouse mouse = g_wide_menu_mouse;
    int ready = g_wide_menu_ready;
    g_wide_menu_mouse = wide_test_menu_mouse;
    g_wide_menu_ready = 1;
    for (unsigned i = 0; i < sizeof aspects / sizeof *aspects; ++i) {
        g_wide_aspect = aspects[i];
        for (int tile = 254; tile <= 508; tile *= 2) {
            float x = 0, y = 0, w = (float)tile, h = w;
            wide_menu_transform(NULL, 0, &x, &w, &y, &h);
            CHECK(fabsf(w * g_wide_aspect / WIDE_NATIVE - h) < .001f);
            CHECK(y + h * 77 / tile > 0 && y + h * 124 / tile < 480);
            if (i == 2) {
                CHECK(x == 0 && w == tile);
                CHECK(fabsf(y + 80) < .001f);
            }
            float nx = (float)tile, ny = nx, nw = nx, nh = nx;
            wide_menu_transform(NULL, 0, &nx, &nw, &ny, &nh);
            CHECK(fabsf(x + w - nx) < .001f && fabsf(y + h - ny) < .001f);
        }
        /* Text, slider and toggle anchors must agree with the point that
           X_MenuPage receives for both clicks and held mouse buttons. */
        for (int j = 0; j <= 640; j += 8) {
            float expected[3] = { (float)j, 265, 0 };
            float p[2] = { expected[0], expected[1] }, w = 32, h = 16;
            wide_menu_transform(NULL, !!(j & 8), p, &w, p + 1, &h);
            float screenX = p[0];
            wide_menu_mouse(expected, NULL, p, 1, 2);
            CHECK(expected[2] == 1 && p[0] == screenX);
            CHECK(fabsf(w * g_wide_aspect / WIDE_NATIVE - 32) < .001f);
        }
    }
    float text[128] = {0}, original[128];
    text[0x16c/4] = 216;
    text[0x170/4] = 265;
    text[0x174/4] = text[0x178/4] = 1;
    memcpy(original, text, sizeof text);
    g_wide_aspect = 16.f / 9;
    g_wide_mode = WIDE_MENU;
    CHECK(wide_draw(text, NULL, 1, wide_test_menu_text) == 1);
    CHECK(!memcmp(original, text, sizeof original));
    void* cursor = g_wide_menu_cursor;
    float x = 640, y = 100, w = 16, h = 16;
    g_wide_menu_cursor = &x;
    wide_menu_transform(&x, 0, &x, &w, &y, &h);
    CHECK(x == 640 && y == 100 && w == 12 && h == 16);
    g_wide_menu_cursor = cursor;
    x = 376; y = 8; w = 256; h = 192;
    wide_menu_transform(NULL, 0, &x, &w, &y, &h);
    CHECK(x + w == 634 && y == 8 && w == 192 && h == 192);
    x = 10; y = 475; w = h = 1;
    wide_menu_transform(NULL, 1, &x, &w, &y, &h);
    CHECK(x == 7.5f && y == 475 && w == .75f && h == 1);
    g_wide_mode = WIDE_NONE;
    g_wide_menu_mouse = mouse;
    g_wide_menu_ready = ready;
    g_wide_aspect = WIDE_NATIVE;
}
