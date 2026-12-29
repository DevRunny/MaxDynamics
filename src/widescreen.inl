/* The driver stretches a 640 x 480 canvas over the entire back buffer.
   The game camera, the menu and the comic each use different cameras. */
#define WIDE_NATIVE (4.0f / 3.0f)

static float g_wide_aspect = WIDE_NATIVE;

static float wide_aspect(void) {
    return g_wide_aspect;
}

static float wide_ratio(unsigned width, unsigned height, int other_fix) {
    if (other_fix || !height || !width)
        return WIDE_NATIVE;
    float ratio = (float)width / (float)height;
    return ratio > WIDE_NATIVE ? ratio : WIDE_NATIVE;
}

#include "wide_draw.inl"
#include "wide_camera.inl"
#include "wide_pages.inl"
#include "wide_menu.inl"

static ThisFn g_wide_hud_render;

static void __fastcall wide_hud_render(void* hud, void* edx) {
    WideMode old = g_wide_mode;
    g_wide_mode = wide_aspect() > WIDE_NATIVE ? WIDE_HUD : WIDE_NONE;
    g_wide_hud_render(hud, edx);
    g_wide_mode = old;
}

static int wide_hud_install(void) {
    static const unsigned char start[] = {0x83,0xec,0x20,0x53,0x56,0x8b,0xf1,0x8b,0x8e,0x97,0,0,0};
    return install_hook(find_sig(0xaf900, start, sizeof start),
        (void*)wide_hud_render, (void**)&g_wide_hud_render);
}

static void wide_hud_transform(int text, float* x, float* w, float y, float h) {
    float scale = WIDE_NATIVE / wide_aspect();
    float anchor = 320.0f;
    if (!text) {
        /* Fades cover the whole frame. The sniper sight has four circular
           quadrants and separate black tiles outside its 440 px diameter.
           Extend the side tiles all the way to the new screen edges. */
        if (*w >= 640 && h >= 480)
            return;
        if (*w == 100 && (*x == 100 || *x == 540) && (h == 20 || h == 220)) {
            *x = 320 + (*x - 320) * scale;
            *w = 320 - 220 * scale;
            return;
        }
    }
    /* Health, hourglass and pills share the left anchor. Keep the ammo
       counter, gun name and notifications together on the right. The
       six inventory slots, subtitles and reticle stay around the centre. */
    if (*x < 100 && (text || y > 320))
        anchor = 0;
    else if (*x > 540 && (text || y > 320))
        anchor = 640;
    *x = anchor + (*x - anchor) * scale;
    *w *= scale;
}

static void wide_transform(WideMode mode, void* object, int is_text, float* x, float* w, float* y, float* h) {
    if (mode == WIDE_MENU)
        wide_menu_transform(object, is_text, x, w, y, h);
    else if (mode == WIDE_HUD)
        wide_hud_transform(is_text, x, w, *y, *h);
    else if (mode == WIDE_CHAPTER || mode == WIDE_LOAD)
        wide_loading_transform(mode, is_text, x, w, y, h);
}

static void wide_backbuffer(unsigned width, unsigned height) {
    static int installed;
    int other = external_widescreen();
    float ratio = wide_ratio(width, height, other);
    game_log("screen: %u x %u, %s", width, height,
        other ? "external widescreen fix" : ratio > WIDE_NATIVE ? "MaxDynamics widescreen" : "native");
    if (ratio > WIDE_NATIVE && !installed) {
        int camera = wide_camera_install();
        int draw = wide_draw_install();
        int pages = camera && draw && wide_pages_install();
        int menu = draw && wide_menu_install();
        int hud = draw && wide_hud_install();
        game_log("widescreen: camera %d pages %d draw %d menu %d HUD %d", camera, pages, draw, menu, hud);
        installed = 1;
    }
    g_wide_aspect = ratio;
}
