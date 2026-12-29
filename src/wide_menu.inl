/* X_MenuModeBase draws the main menu and the pause menu with the same
   640 x 480 camera. The logo is part of the background. The stock script
   places the menu column directly under it at MenuTextOffsetX = 176. */
typedef void (__fastcall *WideMenuMouse)(void*, void*, const float*, unsigned, unsigned);
static WideMenuMouse g_wide_menu_mouse;
static ThisFn g_wide_menu_render;
static void* g_wide_menu_cursor;
static int g_wide_menu_ready;

/* Preserve the entire title on wider displays. At 16:9 the visible
   background spans rows 60..420, inside the artwork's black borders. */
static float wide_menu_frame(void) {
    float width = (16.0f / 9.0f) / wide_aspect();
    return width < 1 ? width : 1;
}

static float wide_menu_column(void) {
    return 320 + (176 - 320) * wide_menu_frame();
}

static void wide_menu_transform(void* object, int text, float* x, float* w, float* y, float* h) {
    float scale = WIDE_NATIVE / wide_aspect();
    if (!text && (*w == 254 || *w == 508) && *h == *w) {
        /* X_SpriteDivider builds the background from square tiles with
           a one-pixel texture gutter. Scale the grid about one centre. */
        float sx = wide_menu_frame(), sy = sx / scale;
        *x = 320 + (*x - 320) * sx;
        *y = 240 + (*y - 240) * sy;
        *w *= sx;
        *h *= sy;
        return;
    }
    if (!text && object && object == g_wide_menu_cursor) {
        /* The native cursor can still move across the full display. */
        *w *= scale;
        return;
    } else if (!text && *w == 256 && *h == 192 && *x == 376 && *y == 8) {
        /* Save preview, eight design pixels from the top right. */
        *x = 640 - (640 - *x) * scale;
    } else if (text && *x == 10 && *y == 475) {
        *x *= scale; /* Tooltip in the lower left. */
    } else {
        *x = wide_menu_column() + (*x - 176) * scale;
    }
    *w *= scale;
}

/* X_MenuPage passes this point to every item, including slider drags.
   Convert it once. Keep the actual mouse sprite in screen coordinates. */
static void __fastcall wide_menu_mouse(void* page, void* edx, const float* point,
                                       unsigned pressed, unsigned held) {
    float local[2];
    if (g_wide_menu_ready && point && wide_aspect() > WIDE_NATIVE) {
        local[0] = 176 + (point[0] - wide_menu_column()) * (wide_aspect() / WIDE_NATIVE);
        local[1] = point[1];
        point = local;
    }
    g_wide_menu_mouse(page, edx, point, pressed, held);
}

static void __fastcall wide_menu_render(void* menu, void* edx) {
    WideMode old = g_wide_mode;
    void* cursor = g_wide_menu_cursor;
    g_wide_mode = g_wide_menu_ready && wide_aspect() > WIDE_NATIVE ? WIDE_MENU : WIDE_NONE;
    g_wide_menu_cursor = rd_ptr(menu, 0x9e);
    __try {
        g_wide_menu_render(menu, edx);
    } __finally {
        g_wide_menu_cursor = cursor;
        g_wide_mode = old;
    }
}

static int wide_menu_install(void) {
    static const unsigned char render[] = {0x51,0x56,0x8b,0xf1,0xe8,0x27,0x24,0x0f,0,0x8b,0x8e,0x32,1,0,0};
    static const unsigned char mouse[] = {0x83,0xec,0x10,0x53,0x55,0x56,0x8b,0xf1,0x8b,0x46,0x26,0x85};
    static const unsigned char cursor[] = {0x8b,0x97,0x9e,0,0,0,0xd9,0x55,0xc8,0xd9,0xc9,0xd9,0x5d,0xd0};
    static const unsigned char dispatch[] = {0x8b,0x8f,0x8e,0,0,0,0xe8,0xbc,0x40,0,0};
    void* draw = find_sig(0x231790, render, sizeof render);
    void* input = find_sig(0x235810, mouse, sizeof mouse);
    g_wide_menu_ready = draw && input && find_sig(0x2316ea, cursor, sizeof cursor) &&
        find_sig(0x231749, dispatch, sizeof dispatch) &&
        install_hook(input, (void*)wide_menu_mouse, (void**)&g_wide_menu_mouse) &&
        install_hook(draw, (void*)wide_menu_render, (void**)&g_wide_menu_render);
    return g_wide_menu_ready;
}
