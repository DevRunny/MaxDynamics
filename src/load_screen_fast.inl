/* In 1.05 both the initial frame and progress updates call 0x5828c0.
   CL != 0 still updates the two bar sprites. It skips only the scene
   render and swap at 0x5829f3, leaving the engine's progress logic intact. */
typedef void (__fastcall *ScreenDrawFn)(unsigned char skip, void* edx, float progress);
static ScreenDrawFn g_screen_draw;
enum { kScreenMaxHz = 30, kScreenMinHz = 8 };
static struct {
    LONGLONG minimum, maximum, interval, last, total;
    float progress;
    unsigned drawn, skipped, throttled;
} g_screen_fast;

static void screen_fast_reset(void) {
    memset(&g_screen_fast, 0, sizeof g_screen_fast);
    g_screen_fast.minimum = (g_qpc_freq.QuadPart + kScreenMaxHz - 1) / kScreenMaxHz;
    g_screen_fast.maximum = (g_qpc_freq.QuadPart + kScreenMinHz - 1) / kScreenMinHz;
    g_screen_fast.interval = g_screen_fast.minimum;
}

/* Aim to spend about 5% of a load on drawing the bar when Present blocks.
   Smooth the measured cost so a single long swap cannot stall progress.
   This only coalesces requests. It never sleeps or changes frame pacing. */
static void screen_fast_cost(LONGLONG elapsed) {
    if (elapsed < 0) return;
    g_screen_fast.total += elapsed;
    LONGLONG target = elapsed > g_screen_fast.maximum / 20 ? g_screen_fast.maximum : elapsed * 20;
    if (target < g_screen_fast.minimum) target = g_screen_fast.minimum;
    g_screen_fast.interval = (g_screen_fast.interval * 3 + target + 2) / 4;
}

/* Preserve the first visible frame even if begin requested no draw. Both
   map progress tables end with DONE at 1.0. Never delay the final frame. */
static unsigned char screen_fast_skip(float progress, LONGLONG now) {
    if (g_screen_fast.drawn && progress > 0.f && progress < 1.f && now >= g_screen_fast.last) {
        LONGLONG age = now - g_screen_fast.last;
        /* Large changes get the previous 30 Hz deadline. Small steps can
           wait for the adaptive interval, always relative to the last draw. */
        int smallStep = progress >= g_screen_fast.progress && progress - g_screen_fast.progress < .125f;
        if (age < g_screen_fast.minimum || (smallStep && age < g_screen_fast.interval)) {
            ++g_screen_fast.skipped;
            if (age >= g_screen_fast.minimum) ++g_screen_fast.throttled;
            return 1;
        }
    }
    g_screen_fast.progress = progress;
    g_screen_fast.last = now;
    ++g_screen_fast.drawn;
    return 0;
}

static void __fastcall screen_fast_draw(unsigned char skip, void* edx, float progress) {
    if (skip || !texture_active()) {
        g_screen_draw(skip, edx, progress);
        return;
    }
    LONGLONG start = load_ticks();
    unsigned char defer = screen_fast_skip(progress, start);
    g_screen_draw(defer, edx, progress);
    if (!defer) screen_fast_cost(load_ticks() - start);
}

static void screen_fast_report(void) {
    if (g_screen_draw)
        game_log("load #%u screen drawn=%u skipped=%u adaptive_skips=%u draw_ms=%.2f interval_ms=%.2f",
            g_load_trace.serial, g_screen_fast.drawn, g_screen_fast.skipped, g_screen_fast.throttled,
            load_ms(g_screen_fast.total), load_ms(g_screen_fast.interval));
}

static void screen_fast_install(void) {
    static const unsigned char draw[] = {
        0xa1,0xc0,0xfc,0x8a,0,0x83,0xec,8,0x85,0xc0,0x56,0x0f,0x84,0x71,1,0,0
    };
    static const unsigned char skipBranch[] = {
        0x84,0xc9,0x89,0x50,0x24,0xc7,0x44,0x24,8,0,0,0,0,0x8b,0x54,0x24,8,
        0x89,0x50,0x28,0xc7,0x40,0x30,0,0,0,0,0x75,0x4f
    };
    if (!find_sig(0x1829d6, skipBranch, sizeof skipBranch) ||
        !install_hook(find_sig(0x1828c0, draw, sizeof draw), (void*)screen_fast_draw, (void**)&g_screen_draw)) {
        g_screen_draw = NULL;
        game_log("load screen limiter unavailable");
    }
}
