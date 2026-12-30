static unsigned test_screen_calls, test_screen_skip;
static float test_screen_progress;

static void __fastcall test_screen_draw(unsigned char skip, void* edx, float progress) {
    CHECK(edx == image);
    ++test_screen_calls;
    test_screen_skip = skip;
    test_screen_progress = progress;
}

static void screen_fast_test(void) {
    LARGE_INTEGER freq = g_qpc_freq;
    DWORD thread = g_texture_thread;
    ScreenDrawFn draw = g_screen_draw;

    /* A skipped frame must not push the next deadline forward. */
    g_qpc_freq.QuadPart = 1000;
    screen_fast_reset();
    CHECK(!screen_fast_skip(0.f, 100));
    CHECK(screen_fast_skip(.1f, 105) && screen_fast_skip(.2f, 133));
    CHECK(!screen_fast_skip(.3f, 134) && screen_fast_skip(.4f, 134));
    CHECK(!screen_fast_skip(1.f, 135) && !screen_fast_skip(.2f, 80));
    CHECK(g_screen_fast.drawn == 4 && g_screen_fast.skipped == 3);

    /* A slow swap lowers the refresh rate only for small changes. Endpoints
       bypass both deadlines and a slow scene never delays a large jump. */
    screen_fast_reset();
    CHECK(g_screen_fast.minimum == 34 && g_screen_fast.maximum == 125);
    CHECK(!screen_fast_skip(0.f, 0));
    screen_fast_cost(10);
    CHECK(g_screen_fast.interval > 34 && g_screen_fast.interval < 125);
    CHECK(screen_fast_skip(.01f, 35));
    CHECK(!screen_fast_skip(.125f, 36));
    CHECK(!screen_fast_skip(1.f, 37));
    CHECK(!screen_fast_skip(0.f, 38));
    for (int i = 0; i < 30; ++i) screen_fast_cost(15);
    CHECK(g_screen_fast.interval > 120 && g_screen_fast.interval <= 125);
    CHECK(screen_fast_skip(.02f, 140));
    CHECK(!screen_fast_skip(.03f, 163));
    CHECK(g_screen_fast.throttled == 2 && g_screen_fast.total == 460);
    for (int i = 0; i < 30; ++i) screen_fast_cost(1);
    CHECK(g_screen_fast.interval <= 36 && g_screen_fast.interval >= 34);
    screen_fast_cost(-1);
    CHECK(g_screen_fast.total == 490);

    /* Force calls into one interval independently of CPU speed. */
    screen_fast_reset();
    g_screen_fast.minimum = g_screen_fast.maximum = g_screen_fast.interval = 1LL << 55;
    g_screen_draw = test_screen_draw;
    test_screen_calls = 0;
    g_texture_thread = GetCurrentThreadId();
    screen_fast_draw(7, image, 0.f);
    CHECK(test_screen_skip == 7 && test_screen_progress == 0.f && !g_screen_fast.drawn);
    screen_fast_draw(0, image, .25f);
    CHECK(!test_screen_skip && test_screen_progress == .25f);
    screen_fast_draw(0, image, .5f);
    CHECK(test_screen_skip == 1 && test_screen_progress == .5f);
    screen_fast_draw(3, image, 1.f);
    CHECK(test_screen_skip == 3 && test_screen_progress == 1.f);
    screen_fast_draw(0, image, 1.f);
    CHECK(!test_screen_skip && test_screen_progress == 1.f);
    g_texture_thread = 0;
    screen_fast_draw(0, image, .75f);
    CHECK(!test_screen_skip && test_screen_calls == 6);
    CHECK(g_screen_fast.drawn == 2 && g_screen_fast.skipped == 1);

    g_screen_draw = draw;
    g_texture_thread = thread;
    g_qpc_freq = freq;
    screen_fast_reset();
    CHECK(!g_screen_fast.drawn && !g_screen_fast.skipped);
}
