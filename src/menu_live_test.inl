/* A retained text object with the four container/visibility operations
   used by the menu. Exercise the same packed rows as the stock UI. */
typedef struct ValueFixture {
    void** table;
    void *owner, *font;
    char number[24];
    float x, y, color[4];
    int prints, shown;
} ValueFixture;
static int value_count, value_frames;
static void* __fastcall value_parent(void* text, void* edx) {
    return ((ValueFixture*)text)->owner;
}
static void __fastcall value_attach(void* text, void* edx, const void* scene) {
    CHECK(!value_parent(text, edx));
    ((ValueFixture*)text)->owner = (void*)scene;
}
static void __fastcall value_detach(void* text, void* edx) {
    CHECK(value_parent(text, edx));
    ((ValueFixture*)text)->owner = NULL;
}
static void __fastcall value_show(void* text, void* edx, int shown) {
    ((ValueFixture*)text)->shown = shown;
}
static void* __fastcall value_create(void* text, void* edx, void* font, int ref) {
    static void* methods[] = { NULL, value_parent, value_attach, value_detach, value_show };
    CHECK(ref == 1 && font);
    memset(text, 0, sizeof(ValueFixture));
    ((ValueFixture*)text)->table = methods;
    ++value_count;
    return text;
}
static void __fastcall value_destroy(void* text, void* edx) {
    CHECK(!value_parent(text, edx) && value_count > 0);
    --value_count;
}
static void __fastcall value_print(void* text, void* edx, const void* number) {
    ValueFixture* v = text;
    ++v->prints;
    strcpy_s(v->number, sizeof v->number, number);
}
static void __fastcall value_font(void* text, void* edx, const void* font) {
    ((ValueFixture*)text)->font = (void*)font;
}
static void __fastcall value_color(void* text, void* edx, const void* color) {
    memcpy(((ValueFixture*)text)->color, color, 16);
}
static void __fastcall value_pos(void* text, void* edx, float x, float y) {
    ((ValueFixture*)text)->x = x;
    ((ValueFixture*)text)->y = y;
}
static float value_before_draw;
static void __fastcall value_tick(void* page, void* edx, float dt) {
    CHECK(dt == .01f);
    value_before_draw = config_menu_get(MENU_BERETTA);
    ++value_frames;
}
static void __fastcall value_hide(void* page, void* edx, unsigned next) {
    CHECK(next == 12 && !value_count);
}
static void __fastcall value_row_die(void* row, void* edx) {
    CHECK(!value_count);
}
static void menu_mouse_test(unsigned char* page, unsigned char* mode, unsigned char* slider, void** rows) {
    unsigned char mouse[0x50] = {0}, buttons[30] = {0}, cursor[0x190] = {0};
    unsigned char marker[0x190] = {0}, other[0x30], second[0x190];
    unsigned char* track = rd_ptr(slider, 0x21);
    ValueFixture* v = (ValueFixture*)g_menu_values[2].text;
    ValueFixture* w = (ValueFixture*)g_menu_values[3].text;
    void* device = mouse;
    g_menu_mouse_slot = &device;
    *(void**)(mouse + 0x49) = buttons;
    *(int*)(mouse + 0x2d) = 2;
    *(void**)(mode + 0x9e) = cursor;
    *(float*)(track + 0x148) = 14;
    memcpy(second, track, sizeof second);
    *(float*)(second + 0x18c) = 285;
    memcpy(other, slider, sizeof other);
    *(int*)(other + 12) = MENU_WORKERS;
    *(void**)(other + 0x21) = second;
    rows[3] = other;
    *(void**)(slider + 0x25) = marker;
    *(float*)(marker + 0x144) = *(float*)(marker + 0x148) = 16;
    *(float*)(marker + 0x188) = 246;
    *(float*)(marker + 0x18c) = 265;
    float* pos = (float*)(cursor + 0x188);
    pos[0] = 196;
    pos[1] = 265;
    buttons[23] = 1;
    menu_page_tick(page, NULL, .01f); /* just opened, ignore the entry click */
    CHECK(value_count == 2 && !strcmp(v->number, "(2.5)") && !strcmp(w->number, "(0)"));
    mouse[0x15] = 0x80;
    menu_page_tick(page, NULL, .01f); /* left drag */
    mouse[0x15] = 0;
    buttons[8] = 1;
    menu_page_tick(page, NULL, .01f); /* simultaneous press */
    buttons[8] = 0;
    pos[0] = 189;
    menu_page_tick(page, NULL, .01f); /* before the track */
    pos[0] = 196;
    pos[1] = 275;
    menu_page_tick(page, NULL, .01f); /* between rows */
    CHECK(config_menu_get(MENU_BERETTA) == 2.5f && config_workers() == 0);
    pos[1] = 265;
    menu_page_tick(page, NULL, .01f); /* stationary cursor over the track */
    CHECK(value_before_draw == 1 && !strcmp(v->number, "(1)") && config_workers() == 0);
    buttons[23] = 0;
    mouse[0x16] = 0x80;
    pos[1] = 285;
    menu_page_tick(page, NULL, .01f); /* holding RMB over a second row */
    CHECK(config_workers() == 0);
    mouse[0x16] = 0;
    buttons[24] = 1;
    menu_page_tick(page, NULL, .01f); /* release */
    CHECK(config_workers() == 0);
    buttons[24] = 0;
    buttons[23] = 1;
    menu_page_tick(page, NULL, .01f);
    CHECK(config_workers() == -1 && !strcmp(w->number, "(Auto)"));
    menu_set_slider(mode, NULL, MENU_BERETTA, .5f);
    pos[0] = 246;
    pos[1] = 257; /* marker projects one pixel above the track */
    menu_page_tick(page, NULL, .01f);
    CHECK(value_before_draw == 1 && !strcmp(v->number, "(1)"));
    menu_page_hide(page, NULL, 12);
    rows[3] = NULL;
    *(void**)(slider + 0x25) = NULL;
    *(void**)(mode + 0x9e) = NULL;
    g_menu_mouse_slot = NULL;
    menu_set_slider(mode, NULL, MENU_BERETTA, .5f);
    menu_set_slider(mode, NULL, MENU_WORKERS, 1.f / 3.f);
    if (!failed) puts("Right click: track, marker, same-frame label, entry, drag, hold and release OK");
}
static void __fastcall toggle_bounds(float* lo, float* hi, void* label) {
    CHECK(rd_ptr(label, 0x168) == image + 4);
    lo[0] = 128; lo[1] = 214;
    hi[0] = 224; hi[1] = 230;
}

static void menu_toggle_mouse_test(unsigned char* page, unsigned char* mode, unsigned char* slider) {
    unsigned char mouse[0x50] = {0}, buttons[30] = {0}, pointer[0x190] = {0};
    unsigned char label[0x190] = {0}, on[0x190] = {0}, off[0x190] = {0};
    unsigned char row[0x30] = {0}, stock[0x30];
    void* device = mouse;
    void* rows[] = { stock, row, slider };
    float* pos = (float*)(pointer + 0x188);
    g_menu_mouse_slot = &device;
    g_menu_bounds = toggle_bounds;
    *(void**)(mouse + 0x49) = buttons;
    *(int*)(mouse + 0x2d) = 2;
    *(void**)(mode + 0x9e) = pointer;
    *(void**)(page + 0x26) = rows;
    *(int*)(page + 0x22) = 2; /* a page without sliders */
    *(void**)row = g_base + 0x3d4c4c;
    *(void**)(row + 4) = label;
    *(void**)(row + 8) = mode;
    *(int*)(row + 0xc) = MENU_IMPULSE_ENABLED;
    *(void**)(row + 0x21) = on;
    *(void**)(row + 0x25) = off;
    row[0x10] = label[0xe0] = 1;
    *(void**)(label + 0x168) = image + 4;
    *(float*)(on + 0x144) = 24;
    *(float*)(on + 0x148) = 16;
    *(float*)(on + 0x188) = 266;
    *(float*)(on + 0x18c) = 222;
    memcpy(off, on, sizeof off);
    *(float*)(off + 0x144) = 16;
    memcpy(stock, row, sizeof stock);
    *(int*)(stock + 0xc) = 1;
    pos[0] = 266; pos[1] = 222;
    buttons[23] = 1;
    menu_page_tick(page, NULL, .01f);
    CHECK(g_values_page == page && !value_count && !config_push(3));
    pos[0] = 256; /* the hidden On sprite is wider */
    menu_page_tick(page, NULL, .01f);
    CHECK(!config_push(3));
    pos[0] = 266;
    row[0x10] = 0;
    menu_page_tick(page, NULL, .01f);
    row[0x10] = 1;
    label[0xe0] = 0;
    menu_page_tick(page, NULL, .01f);
    label[0xe0] = 1;
    mouse[0x15] = 0x80;
    menu_page_tick(page, NULL, .01f);
    CHECK(!config_push(3));
    mouse[0x15] = 0;
    menu_page_tick(page, NULL, .01f);
    CHECK(config_push(3) == 2.5f && config_menu_get(MENU_BERETTA) == 2.5f);
    menu_page_hide(page, NULL, 12);
    CHECK(!g_values_page);

    *(int*)(page + 0x22) = 3; /* mixed page */
    *(int*)(row + 0xc) = MENU_PRONE;
    menu_set_toggle(mode, NULL, MENU_PRONE, 1);
    menu_page_tick(page, NULL, .01f);
    CHECK(value_count == 1 && g_prone_enabled);
    pos[0] = 256; /* On */
    menu_page_tick(page, NULL, .01f);
    CHECK(!g_prone_enabled && !config_menu_get(MENU_PRONE));
    menu_set_toggle(mode, NULL, MENU_PRONE, 1);
    buttons[23] = 0;
    mouse[0x16] = 0x80;
    pos[0] = 176;
    menu_page_tick(page, NULL, .01f);
    CHECK(g_prone_enabled);
    mouse[0x16] = 0;
    buttons[23] = 1;
    menu_page_tick(page, NULL, .01f); /* label */
    CHECK(!g_prone_enabled && config_push(3) == 2.5f);
    menu_page_hide(page, NULL, 12);
    menu_set_toggle(mode, NULL, MENU_IMPULSE_ENABLED, 0);
    *(void**)(mode + 0x9e) = NULL;
    *(void**)(page + 0x26) = NULL;
    g_menu_mouse_slot = NULL;
    g_menu_bounds = NULL;
    if (!failed) puts("Right click: toggle-only and mixed pages, visible icon, label, lock and live effects OK");
}

static void menu_values_test(void) {
    unsigned char mode[0x140] = {0}, page[0x30] = {0}, slider[0x30] = {0}, stock[0x30];
    unsigned char bar[0x190] = {0}, label[0x190] = {0}, button[0x30];
    void* rows[12] = {button, stock, slider};
    ValueFixture* v = (ValueFixture*)g_menu_values[2].text;
    g_page_tick = value_tick;
    g_page_hide = value_hide;
    g_slider_destroy = value_row_die;
    g_menu_text.create = value_create;
    g_menu_text.destroy = value_destroy;
    g_menu_text.print = value_print;
    g_menu_text.font = value_font;
    g_menu_text.color = value_color;
    g_menu_text.position = value_pos;
    *(void**)(mode + 0x8e) = page;
    *(void**)(mode + 0x12e) = image;
    *(void**)(page + 8) = mode;
    *(int*)(page + 0x22) = 12;
    *(void**)(page + 0x26) = rows;
    *(void**)slider = g_base + 0x3d4c0c;
    *(void**)(slider + 4) = label;
    *(void**)(slider + 8) = mode;
    *(int*)(slider + 12) = MENU_BERETTA;
    *(void**)(slider + 0x21) = bar;
    *(float*)(bar + 0x144) = 112;
    *(float*)(bar + 0x188) = 186;
    *(float*)(bar + 0x18c) = 265;
    *(void**)(label + 0x168) = image + 4;
    *(float*)(label + 0x17c) = 220;
    memcpy(stock, slider, sizeof stock);
    *(int*)(stock + 12) = 1;
    memcpy(button, slider, sizeof button);
    *(void**)button = g_base + 0x3d4c4c;
    g_menu.served = 0;
    menu_page_tick(page, NULL, .01f);
    CHECK(!value_count && value_frames == 1);
    g_menu.served = 1;
    menu_page_tick(page, NULL, .01f);
    CHECK(value_count == 1 && v->shown && v->owner == image && v->prints == 1);
    CHECK(!strcmp(v->number, "(2.5)") && v->font == image + 4 && v->color[0] == 220);
    CHECK(v->x == 306 && v->y == 265);
    *(void**)(label + 0x168) = image + 8;
    *(float*)(bar + 0x188) = 190;
    menu_page_tick(page, NULL, .01f);
    CHECK(value_count == 1 && v->prints == 1 && v->font == image + 8 && v->x == 310);
    menu_set_slider(mode, NULL, MENU_BERETTA, .56f);
    menu_page_tick(page, NULL, .01f);
    CHECK(value_count == 1 && v->prints == 2 && !strcmp(v->number, "(2.8)"));
    menu_page_hide(page, NULL, 12);
    CHECK(!value_count && !g_values_page);
    menu_set_slider(mode, NULL, MENU_BERETTA, .5f);
    menu_page_tick(page, NULL, .01f);
    CHECK(value_count == 1 && !strcmp(v->number, "(2.5)"));
    menu_slider_destroy(slider, NULL);
    menu_page_hide(page, NULL, 12);
    CHECK(!value_count && value_frames == 5);
    menu_mouse_test(page, mode, slider, rows);
    menu_toggle_mouse_test(page, mode, slider);
    if (!failed) puts("Slider labels: native track, highlight, live values, page hide and teardown OK");
}

/* Exercise the pause menu through the same callbacks as the game, with
   the optional features initially off. No hook reinstall or level load. */
static void menu_live_test(const wchar_t* ini) {
    config_load(ini);
    guns_clear();
    dive_reset();
    knock_reset();
    g_weapon_enabled = g_knock_enabled = g_prone_enabled = g_dive_enabled = 0;
    g_near_active = g_finishing_knock = 0;
    g_ready.weapons = g_ready.jump = g_ready.prone = g_ready.knock = g_ready.dive = 1;
    g_near_enabled = g_menu.served = 1;
    g_player = actor;
    g_camera = image;
    CHECK(!wants_knock() && !config_weapon_physics() && !config_shoot_dodge());
    menu_set_toggle(NULL, NULL, MENU_BOSS_FALLS, 1);
    menu_set_toggle(NULL, NULL, MENU_BOSS_DISARM, 1);
    CHECK(!config_menu_get(MENU_BOSS_FALLS) && !config_menu_get(MENU_BOSS_DISARM));
    CHECK(!menu_get_toggle(NULL, NULL, MENU_NEAR_ID) && !g_near_active);
    CHECK(!menu_get_toggle(NULL, NULL, MENU_FATAL) && config_menu_get(MENU_FATAL));
    menu_set_toggle(NULL, NULL, MENU_NEAR_ID, 0);
    CHECK(config_menu_get(MENU_NEAR_ID));
    CHECK(menu_resumed() && !menu_resumed());
    game_menu_seen();
    game_menu_loaded_save();
    CHECK(!menu_resumed());
    game_menu_seen();
    g_camera = NULL;
    CHECK(!menu_resumed());

    menu_set_toggle(NULL, NULL, MENU_ENEMIES, 1);
    CHECK(g_knock_enabled && g_near_active && config_fatal_reactions());
    CHECK(!config_hold_weapon_on_death());
    menu_set_toggle(NULL, NULL, MENU_WEAPONS, 1);
    CHECK(g_weapon_enabled && guns_running() && config_hold_weapon_on_death());
    CHECK(!menu_get_toggle(NULL, NULL, MENU_BOSS_FALLS) && !menu_get_toggle(NULL, NULL, MENU_BOSS_DISARM));
    menu_set_toggle(NULL, NULL, MENU_BOSS_DISARM, 1);
    CHECK(config_boss_disarm() && !config_boss_falls());
    menu_set_toggle(NULL, NULL, MENU_BOSS_FALLS, 1);
    CHECK(config_boss_disarm() && config_boss_falls());
    menu_set_toggle(NULL, NULL, MENU_ENEMIES, 0);
    CHECK(!g_knock_enabled && !g_near_active && !config_hold_weapon_on_death());
    CHECK(menu_get_toggle(NULL, NULL, MENU_BOSS_DISARM) && !menu_get_toggle(NULL, NULL, MENU_BOSS_FALLS));
    CHECK(g_weapon_enabled && !menu_get_toggle(NULL, NULL, MENU_HOLD) && config_menu_get(MENU_HOLD));
    menu_set_toggle(NULL, NULL, MENU_ENEMIES, 1);
    CHECK(menu_get_toggle(NULL, NULL, MENU_HOLD) && menu_get_toggle(NULL, NULL, MENU_NEAR_ID));
    menu_set_toggle(NULL, NULL, MENU_WEAPONS, 0);
    CHECK(!g_weapon_enabled && !menu_get_toggle(NULL, NULL, MENU_HOLD) && g_near_active);
    CHECK(!menu_get_toggle(NULL, NULL, MENU_BOSS_DISARM) && menu_get_toggle(NULL, NULL, MENU_BOSS_FALLS));
    menu_set_toggle(NULL, NULL, MENU_WEAPONS, 1);
    CHECK(config_boss_disarm() && config_boss_falls());
    menu_set_toggle(NULL, NULL, MENU_BOSS_DISARM, 0);
    menu_set_toggle(NULL, NULL, MENU_BOSS_FALLS, 0);
    CHECK(!config_boss_disarm() && !config_boss_falls() && g_weapon_enabled && g_knock_enabled);
    menu_set_toggle(NULL, NULL, MENU_WEAPONS, 0);
    menu_set_toggle(NULL, NULL, MENU_ENEMIES, 0);

    menu_set_toggle(NULL, NULL, MENU_GRENADE_HIT, 1);
    CHECK(!g_knock_enabled && !config_grenade_impact() && !config_menu_get(MENU_GRENADE_HIT));
    menu_set_toggle(NULL, NULL, MENU_KNOCK, 1);
    menu_set_toggle(NULL, NULL, MENU_GRENADE_HIT, 1);
    CHECK(g_knock_enabled && config_grenade_impact());
    menu_set_toggle(NULL, NULL, MENU_OBJECT_PLAYER, 1);
    menu_set_toggle(NULL, NULL, MENU_KNOCK_MASTER, 0);
    CHECK(!g_knock_enabled && !config_grenade_impact() && !config_any_blast(1));
    CHECK(!menu_get_toggle(NULL, NULL, MENU_OBJECT_PLAYER) && !menu_get_toggle(NULL, NULL, MENU_KNOCK));
    menu_set_toggle(NULL, NULL, MENU_OBJECT_PLAYER, 0);
    menu_set_toggle(NULL, NULL, MENU_KNOCK_MASTER, 1);
    CHECK(g_knock_enabled && config_object_blast(1) && config_grenade_impact());
    CHECK(menu_get_toggle(NULL, NULL, MENU_GRENADE_HIT));
    menu_set_toggle(NULL, NULL, MENU_KNOCK, 0);
    CHECK(g_knock_enabled && !config_grenade_impact());
    g_fall_cam.actor = actor;
    menu_set_toggle(NULL, NULL, MENU_OBJECT_PLAYER, 0);
    CHECK(!wants_knock() && g_knock_enabled && g_finishing_knock);
    g_fall_cam.actor = NULL;
    menu_set_toggle(NULL, NULL, MENU_BLAST_ENEMIES, 1);
    CHECK(g_knock_enabled && !g_finishing_knock);
    CHECK(menu_get_toggle(NULL, NULL, MENU_BOSS_BLAST) && config_boss_blast());
    menu_set_toggle(NULL, NULL, MENU_BOSS_BLAST, 0);
    CHECK(!config_boss_blast() && config_grenade_blast(0) && g_knock_enabled);
    menu_set_toggle(NULL, NULL, MENU_OBJECT_ENEMIES, 1);
    menu_set_toggle(NULL, NULL, MENU_BLAST_ENEMIES, 0);
    CHECK(!config_boss_blast() && config_object_blast(0));
    menu_set_toggle(NULL, NULL, MENU_BOSS_BLAST, 1);
    CHECK(config_boss_blast() && !config_boss_falls() && !config_boss_disarm());
    menu_set_toggle(NULL, NULL, MENU_KNOCK_MASTER, 0);
    CHECK(!menu_get_toggle(NULL, NULL, MENU_BOSS_BLAST) && !g_knock_enabled);
    menu_set_toggle(NULL, NULL, MENU_KNOCK_MASTER, 1);
    CHECK(config_boss_blast());
    menu_set_toggle(NULL, NULL, MENU_OBJECT_ENEMIES, 0);
    menu_set_toggle(NULL, NULL, MENU_BLAST_PLAYER, 1);
    CHECK(!menu_get_toggle(NULL, NULL, MENU_BOSS_BLAST) && config_grenade_blast(1));
    menu_set_toggle(NULL, NULL, MENU_BOSS_BLAST, 0);
    CHECK(config_menu_get(MENU_BOSS_BLAST) == 1);
    menu_set_toggle(NULL, NULL, MENU_BLAST_PLAYER, 0);
    CHECK(!g_knock_enabled);

    menu_set_toggle(NULL, NULL, MENU_ACTIVE, 1);
    CHECK(!config_active_ragdoll() && !config_menu_get(MENU_ACTIVE));
    menu_set_toggle(NULL, NULL, MENU_DODGE, 1);
    menu_set_toggle(NULL, NULL, MENU_ACTIVE, 1);
    CHECK(g_dive_enabled && config_active_ragdoll());
    menu_set_toggle(NULL, NULL, MENU_KNOCK_MASTER, 0);
    CHECK(g_dive_enabled && menu_get_toggle(NULL, NULL, MENU_ACTIVE) && !g_knock_enabled);
    menu_set_toggle(NULL, NULL, MENU_KNOCK_MASTER, 1);
    menu_set_toggle(NULL, NULL, MENU_DODGE, 0);
    CHECK(!g_dive_enabled && !config_active_ragdoll() && !menu_get_toggle(NULL, NULL, MENU_ACTIVE));
    CHECK(config_menu_get(MENU_ACTIVE));
    menu_set_toggle(NULL, NULL, MENU_PRONE, 1);
    CHECK(g_prone_enabled);
    menu_set_toggle(NULL, NULL, MENU_PRONE, 0);
    CHECK(!g_prone_enabled);
    menu_set_toggle(NULL, NULL, MENU_FPS, 0);
    CHECK(!g_jump_enabled);
    menu_set_toggle(NULL, NULL, MENU_FPS, 1);
    CHECK(g_jump_enabled);

    menu_set_slider(NULL, NULL, MENU_WORKERS, 0.333333f);
    menu_set_slider(NULL, NULL, MENU_GRAVITY, 1);
    menu_set_slider(NULL, NULL, MENU_IMPULSE_ID, .2f);
    menu_set_slider(NULL, NULL, MENU_BERETTA, .5f);
    CHECK(!config_workers() && config_gravity() == 3 && config_push(3) == 2.5f && config_push(4) == 1);
    menu_set_toggle(NULL, NULL, MENU_IMPULSE_ENABLED, 0);
    CHECK(!config_push(3) && !config_push(4) && config_menu_get(MENU_BERETTA) == 2.5f);
    menu_values_test();
    menu_set_toggle(NULL, NULL, MENU_IMPULSE_ENABLED, 1);
    CHECK(config_push(3) == 2.5f && config_push(4) == 1);
    g_menu.served = 0;
    if (!failed) puts("pause menu live activation, dependencies, resume and save load test ok");
}
