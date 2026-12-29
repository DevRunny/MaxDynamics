#include "widescreen.c"

static int failed;
static unsigned char image[0x500000];
#define CHECK(x) do { if (!(x)) { \
    printf("FAIL: %s(%d) %s\n", __FILE__, __LINE__, #x); \
    failed = 1; \
} } while (0)

#include "wide_camera_test.inl"
#include "wide_menu_test.inl"
#include "wide_pages_test.inl"

/* Render through the real quad adapter with a fake engine callback.
   The next frame must see the exact coordinates from the game's script. */
static unsigned char __fastcall wide_test_sprite(void* object, void* edx) {
    float* pos = (float*)((char*)object + 0x188);
    float* size = (float*)((char*)object + 0x144);
    CHECK(pos[0] == 18.75f && pos[1] == 478);
    CHECK(size[0] == 33.75f && size[1] == 90);
    return 7;
}

static void widescreen_test(void) {
    CHECK(wide_ratio(0, 0, 0) == WIDE_NATIVE);
    CHECK(wide_ratio(1280, 1024, 0) == WIDE_NATIVE);
    CHECK(wide_ratio(1024, 768, 0) == WIDE_NATIVE);
    CHECK(wide_ratio(2560, 1440, 1) == WIDE_NATIVE);
    CHECK(wide_ratio(1920, 1080, 0) == 16.f / 9.f);
    const unsigned widths[] = {1440, 1728, 1920, 2560, 3840};
    for (int i = 0; i < 5; ++i) {
        float width = (float)widths[i], x = 320, w = 12;
        g_wide_aspect = wide_ratio(widths[i], 1080, 0);
        wide_hud_transform(0, &x, &w, 240, 12);
        CHECK(x == 320 && fabsf(w * width / 640 - 12 * 1080.f / 480) < .001f);
        x = 620;
        w = 1;
        wide_hud_transform(1, &x, &w, 400.5f, 1);
        CHECK(fabsf((640 - x) * width / 640 - 45) < .001f);
        x = 100;
        w = 100;
        wide_hud_transform(0, &x, &w, 240, 220);
        CHECK(x == w && fabsf((320 - x) * width / 640 - 495) < .001f);
        x = 540;
        w = 100;
        wide_hud_transform(0, &x, &w, 460, 20);
        CHECK(fabsf(x + w - 640) < .001f);
        x = 320;
        w = 640;
        wide_hud_transform(0, &x, &w, 240, 480);
        CHECK(x == 320 && w == 640);
    }
    float sprite[128] = {0}, original[128];
    sprite[0x188/4] = 25;
    sprite[0x18c/4] = 478;
    sprite[0x144/4] = 45;
    sprite[0x148/4] = 90;
    memcpy(original, sprite, sizeof original);
    g_wide_aspect = wide_ratio(2560, 1440, 0);
    g_wide_mode = WIDE_HUD;
    for (int i = 0; i < 100; ++i)
        CHECK(wide_draw(sprite, NULL, 0, wide_test_sprite) == 7);
    CHECK(!memcmp(original, sprite, sizeof original));
    g_wide_mode = WIDE_NONE;
    g_wide_aspect = WIDE_NATIVE;
}

int main(void) {
    widescreen_test();
    wide_camera_test();
    wide_menu_test();
    wide_pages_test();
    if (!failed)
        puts("widescreen test ok");
    return failed;
}
