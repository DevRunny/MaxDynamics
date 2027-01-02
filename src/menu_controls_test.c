/* Test the menu dispatchers with a fake R_File and the real INI reader. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"

#define MAXDYNAMICS_MENU_TEST
static unsigned seen, changes;
static int changed_id;
static float changed_value;
static void game_log(const char* fmt, ...) { (void)fmt; }
static void game_menu_seen(void) { ++seen; }
static void game_menu_changed(int id) {
    ++changes;
    changed_id = id;
    changed_value = config_menu_get(id);
}
#include "menu_game.inl"

static unsigned forwarded, reads, alternate;
static int forwarded_id;
static float forwarded_slider;
static unsigned forwarded_toggle;
static const char stock[] = "[Menu]{[Properties]Name=\"\";[Menu]{[Properties]Name=GCID_OPTIONS;"
    "[Menu]{[Properties]Name=GCID_SOUND;[Back]Name=GCID_BACK;ID=0;}"
    "[Back]Name=GCID_BACK;ToolTip=GCID_BACK_TIP;ID=0;}[Menu]{[Properties]Name=GCID_CREDITS;}}";
static unsigned __fastcall size_of(void* file, void* edx, const char* path) {
    (void)file; (void)edx; (void)path;
    return alternate ? alternate : sizeof(stock) - 1;
}
static void __fastcall copy_of(void* file, void* edx, void* dest, const char* path, unsigned n) {
    (void)file; (void)edx; (void)path;
    ++reads;
    if (n == sizeof(stock) - 1) memcpy(dest, stock, n);
}
static unsigned char __fastcall get_switch(void* self, void* edx, int id) {
    (void)self; (void)edx;
    ++forwarded;
    forwarded_id = id;
    return 0;
}
static void __fastcall set_switch(void* self, void* edx, int id, unsigned value) {
    get_switch(self, edx, id);
    forwarded_toggle = value;
}
static float __fastcall get_slider(void* self, void* edx, int id) {
    (void)self; (void)edx;
    ++forwarded;
    forwarded_id = id;
    return .125f;
}
static void __fastcall set_slider(void* self, void* edx, int id, float value) {
    get_slider(self, edx, id);
    forwarded_slider = value;
}

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "menu dispatch line %d: %s\n", __LINE__, #expr); \
    goto done; } } while (0)

static int check_forwarding(void) {
    unsigned calls = forwarded;
    /* All original IDs, both out-of-range neighbours, and controls using
       the wrong dispatcher must stay with Max Payne. */
    for (int id = 0; id <= 10; ++id) {
        CHECK(!menu_get_toggle(NULL, NULL, id) && forwarded_id == id);
        menu_set_toggle(NULL, NULL, id, 0x7701);
        CHECK(forwarded_id == id && forwarded_toggle == 0x7701);
        CHECK(menu_get_slider(NULL, NULL, id) == .125f && forwarded_id == id);
        menu_set_slider(NULL, NULL, id, .75f);
        CHECK(forwarded_id == id && forwarded_slider == .75f);
        calls += 4;
    }
    /* Internal effect IDs have no native controls. Neither dispatcher can change them. */
    for (int id = MENU_VISIBLE_END; id < MENU_END; ++id) {
        CHECK(!menu_setting(id) && config_wounds(id));
        CHECK(!menu_get_toggle(NULL, NULL, id) && forwarded_id == id);
        menu_set_toggle(NULL, NULL, id, 0);
        CHECK(menu_get_slider(NULL, NULL, id) == .125f && forwarded_id == id);
        menu_set_slider(NULL, NULL, id, 0);
        CHECK(config_wounds(id));
        calls += 4;
    }
    menu_set_slider(NULL, NULL, MENU_FIRST - 1, -3);
    CHECK(forwarded_id == MENU_FIRST - 1 && forwarded_slider == -3);
    menu_set_toggle(NULL, NULL, MENU_END, 0x1234);
    CHECK(forwarded_id == MENU_END && forwarded_toggle == 0x1234);
    CHECK(!menu_get_toggle(NULL, NULL, MENU_IMPULSE_ID));
    menu_set_toggle(NULL, NULL, MENU_IMPULSE_ID, 1);
    CHECK(menu_get_slider(NULL, NULL, MENU_NEAR_ID) == .125f);
    menu_set_slider(NULL, NULL, MENU_NEAR_ID, 0);
    CHECK(forwarded == calls + 6 && !seen && !changes);
    return 1;
done:
    return 0;
}

/* Slider steps are hundredths. Check the game positions against the
   expected INI units independently of the UI's conversion formula. */
static float decimal(int units) {
    /* A reciprocal rounded to float can be one ULP off under /fp:fast. */
    return (float)(units / 100.0);
}

static int check_slider_text(void) {
    char text[24];
    CHECK(!menu_slider_text(MENU_FIRST - 1, 0, text, sizeof text));
    CHECK(!menu_slider_text(MENU_VISIBLE_END, 0, text, sizeof text));
    CHECK(!menu_slider_text(MENU_JUMP, .2f, text, sizeof text));
    CHECK(!menu_slider_text(MENU_WEIGHT, 5.1f, text, sizeof text));
    CHECK(!menu_slider_text(MENU_WORKERS, -.5f, text, sizeof text));
    CHECK(!menu_slider_text(MENU_WORKERS, strtof("nan", NULL), text, sizeof text));
    CHECK(!menu_slider_text(MENU_IMPULSE_ID, strtof("inf", NULL), text, sizeof text));
    CHECK(!menu_slider_text(MENU_WORKERS, -1, NULL, 7));
    text[0] = 'x';
    CHECK(!menu_slider_text(MENU_WORKERS, -1, text, 0) && text[0] == 'x');
    text[6] = 'x';
    CHECK(!menu_slider_text(MENU_WORKERS, -1, text, 6) && !text[0] && text[6] == 'x');
    CHECK(menu_slider_text(MENU_WORKERS, -1, text, 7) && !strcmp(text, "(Auto)"));
    CHECK(menu_slider_text(MENU_IMPULSE_ID, -0.f, text, 4) && !strcmp(text, "(0)"));
    CHECK(menu_slider_text(MENU_JUMP, 1.234567f, text, sizeof text) && !strcmp(text, "(1.234567)"));
    return 1;
done:
    return 0;
}

static int check_slider(int id, int low, int high, int step) {
    int ticks = (high - low) / step + 1;
    const MenuSettingInfo* s = menu_setting(id);
    unsigned before = changes, visits = seen;
    float original = config_menu_get(id);
    CHECK(s && s->ticks == ticks && s->low == decimal(low) && s->high == decimal(high));
    float position = menu_get_slider(NULL, NULL, id);
    CHECK(seen == visits + 1 && position >= 0 && position <= 1);
    menu_set_slider(NULL, NULL, id, position);
    menu_set_slider(NULL, NULL, id, strtof("inf", NULL));
    menu_set_slider(NULL, NULL, id, strtof("-inf", NULL));
    menu_set_slider(NULL, NULL, id, strtof("nan", NULL));
    CHECK(config_menu_get(id) == original && changes == before);
    for (int tick = 0; tick < ticks; ++tick) {
        char text[7], expected[16];
        int units = low + tick * step;
        float target = decimal(units);
        float normalized = (float)tick / (ticks - 1);
        int different = config_menu_get(id) != target;
        visits = seen;
        menu_set_slider(NULL, NULL, id, normalized);
        if (config_menu_get(id) != target)
            fprintf(stderr, "tick %d: expected %.9g, got %.9g\n", tick, target, config_menu_get(id));
        CHECK(seen == visits + 1 && config_menu_get(id) == target);
        if (units == -100) strcpy_s(expected, sizeof expected, "(Auto)");
        else if (units % 10) sprintf_s(expected, sizeof expected, "(%d.%02d)", units / 100, units % 100);
        else if (units % 100) sprintf_s(expected, sizeof expected, "(%d.%d)", units / 100, units / 10 % 10);
        else sprintf_s(expected, sizeof expected, "(%d)", units / 100);
        CHECK(menu_slider_text(id, config_menu_get(id), text, sizeof text) && !strcmp(text, expected));
        CHECK(changes == before + different);
        if (different) CHECK(changed_id == id && changed_value == target);
        CHECK(fabsf(menu_get_slider(NULL, NULL, id) - normalized) < .000001f);
        before = changes;
    }
    menu_set_slider(NULL, NULL, id, 4.f);
    CHECK(changes == before && config_menu_get(id) == decimal(high));
    menu_set_slider(NULL, NULL, id, -1.f);
    CHECK(changes == before + 1 && config_menu_get(id) == decimal(low));
    return 1;
done:
    fprintf(stderr, "slider ID %d\n", id);
    return 0;
}

static int check_slider_resets(const wchar_t* path) {
    float before[MENU_VISIBLE_END - MENU_FIRST];
    unsigned calls = forwarded, saved = changes;
    for (int id = MENU_FIRST; id < MENU_VISIBLE_END; ++id)
        before[id - MENU_FIRST] = config_menu_get(id);
    menu_reset_slider(1);
    menu_reset_slider(MENU_WOUNDS_MASTER);
    menu_reset_slider(MENU_VISIBLE_END);
    CHECK(changes == saved && forwarded == calls);
    int sliders = 0;
    for (int id = MENU_FIRST; id < MENU_VISIBLE_END; ++id) {
        const MenuSettingInfo* s = menu_setting(id);
        if (!s->ticks) continue;
        float usual = id == MENU_WORKERS ? -1.f : id == MENU_DODGE_HEIGHT ? 2.f :
            id == MENU_EXPLOSION_TIME ? .2f :
            (id == MENU_MOLOTOV_TIME || id == MENU_IMPULSE_ID) ? 2.5f : 1.f;
        CHECK(config_menu_set(id, usual == s->low ? s->high : s->low));
        menu_reset_slider(id);
        CHECK(changes == ++saved && changed_id == id && changed_value == usual);
        menu_reset_slider(id);
        CHECK(changes == saved);
        before[id - MENU_FIRST] = usual;
        config_load(path);
        for (int other = MENU_FIRST; other < MENU_VISIBLE_END; ++other)
            CHECK(config_menu_get(other) == before[other - MENU_FIRST]);
        ++sliders;
    }
    CHECK(sliders == 23 && forwarded == calls);
    puts("Right-click defaults: 23 sliders, unchanged neighbours, repeat and INI reload OK");
    return 1;
done:
    return 0;
}

static int check_toggle_resets(const wchar_t* path) {
    float before[MENU_VISIBLE_END - MENU_FIRST];
    unsigned calls = forwarded, saved = changes;
    int on = 0, off = 0;
    for (int id = MENU_FIRST; id < MENU_VISIBLE_END; ++id)
        before[id - MENU_FIRST] = config_menu_get(id);
    menu_reset_toggle(1);
    menu_reset_toggle(MENU_IMPULSE_ID);
    menu_reset_toggle(MENU_VISIBLE_END);
    CHECK(changes == saved && forwarded == calls);
    for (int id = MENU_FIRST; id < MENU_VISIBLE_END; ++id) {
        const MenuSettingInfo* s = menu_setting(id);
        if (s->ticks) continue;
        CHECK(config_switch_available(id) && config_menu_set(id, 1.f - s->usual));
        menu_reset_toggle(id);
        CHECK(changes == ++saved && changed_id == id && changed_value == s->usual);
        CHECK(menu_get_toggle(NULL, NULL, id) == s->usual);
        menu_reset_toggle(id);
        CHECK(changes == saved);
        config_load(path);
        for (int other = MENU_FIRST; other < MENU_VISIBLE_END; ++other)
            CHECK(config_menu_get(other) == (other == id ? s->usual : before[other - MENU_FIRST]));
        /* Restore parent switches so later children remain available. */
        CHECK(config_menu_set(id, before[id - MENU_FIRST]));
        if (s->usual) ++on;
        else ++off;
    }
    CHECK(on == 12 && off == 20 && forwarded == calls);
    puts("Right-click defaults: 32 switches, 12 On, 20 Off, locked, repeat and INI reload OK");
    return 1;
done:
    return 0;
}

static int check_controls(void) {
    unsigned calls = forwarded;
    int toggles = 0, sliders = 0;
    /* Exercise every switch with all its prerequisites available. */
    CHECK(config_menu_set(MENU_DODGE, 1) && config_menu_set(MENU_WEAPONS, 1) &&
          config_menu_set(MENU_KNOCK, 1) && config_menu_set(MENU_BLAST_ENEMIES, 1));
    for (int id = MENU_FIRST; id < MENU_VISIBLE_END; ++id) {
        if (id >= MENU_IMPULSE_ID && id <= MENU_SNIPER)
            CHECK(check_slider(id, 0, 500, 10));
        else if (id == MENU_WORKERS)
            CHECK(check_slider(id, -100, 200, 100));
        else if (id == MENU_JUMP || id == MENU_DODGE_HEIGHT)
            CHECK(check_slider(id, 25, 200, 5));
        else if (id == MENU_WEIGHT)
            CHECK(check_slider(id, 20, 500, 10));
        else if (id == MENU_GRAVITY)
            CHECK(check_slider(id, 20, 300, 10));
        else if (id == MENU_EXPLOSION_TIME)
            CHECK(check_slider(id, 0, 300, 5));
        else if (id == MENU_MOLOTOV_TIME)
            CHECK(check_slider(id, 0, 600, 10));
        else {
            char text[24];
            unsigned before = changes, visits = seen;
            unsigned initial = (unsigned)config_menu_get(id);
            CHECK(!menu_setting(id)->ticks && menu_get_toggle(NULL, NULL, id) == initial);
            CHECK(!menu_slider_text(id, config_menu_get(id), text, sizeof text));
            menu_set_toggle(NULL, NULL, id, 0x7700 | initial);
            CHECK(changes == before && seen == visits + 2);
            menu_set_toggle(NULL, NULL, id, 0x7700 | !initial);
            CHECK(changes == before + 1 && changed_id == id && changed_value == !initial);
            CHECK(menu_get_toggle(NULL, NULL, id) == !initial && seen == visits + 4);
            menu_set_toggle(NULL, NULL, id, initial);
            CHECK(changes == before + 2 && changed_id == id && changed_value == initial);
            ++toggles;
            continue;
        }
        ++sliders;
    }
    CHECK(calls == forwarded && sliders == 23 && toggles == 32);
    return 1;
done:
    return 0;
}

static int check_wound_control(const wchar_t* path) {
    unsigned before = changes;
    for (unsigned enabled = 0; enabled <= 1; ++enabled) {
        menu_set_toggle(NULL, NULL, MENU_WOUNDS_MASTER, enabled);
        CHECK(changes == before + 1 + enabled && changed_id == MENU_WOUNDS_MASTER);
        CHECK(menu_get_toggle(NULL, NULL, MENU_WOUNDS_MASTER) == enabled);
        for (int id = MENU_WOUNDS_MASTER; id < MENU_END; ++id)
            CHECK(config_wounds(id) == (int)enabled);
        config_load(path);
        CHECK(menu_get_toggle(NULL, NULL, MENU_WOUNDS_MASTER) == enabled);
        for (int id = MENU_WOUNDS_MASTER; id < MENU_END; ++id)
            CHECK(config_wounds(id) == (int)enabled);
    }
    return 1;
done:
    return 0;
}

static int check_disarm_controls(const wchar_t* path) {
    /* A disabled parent masks each choice without saving the displayed Off. */
    menu_set_toggle(NULL, NULL, MENU_DISARM_BERETTA, 0);
    menu_set_toggle(NULL, NULL, MENU_DISARM_PUMP, 1);
    CHECK(!config_disarm_weapon(3) && config_disarm_weapon(4) && config_disarm_weapon(7));
    menu_set_toggle(NULL, NULL, MENU_WEAPONS, 0);
    unsigned before = changes;
    for (int id = MENU_DISARM_BERETTA; id <= MENU_DISARM_SNIPER; ++id) {
        CHECK(!menu_get_toggle(NULL, NULL, id));
        menu_set_toggle(NULL, NULL, id, !config_menu_get(id));
        menu_reset_toggle(id);
    }
    CHECK(changes == before && !config_disarm_weapon(4) && !config_disarm_weapon(7));
    config_load(path);
    CHECK(!config_weapon_physics() && !config_disarm_weapon(4) && !config_disarm_weapon(7));
    menu_set_toggle(NULL, NULL, MENU_WEAPONS, 1);
    CHECK(!menu_get_toggle(NULL, NULL, MENU_DISARM_BERETTA));
    CHECK(menu_get_toggle(NULL, NULL, MENU_DISARM_DUAL_BERETTA));
    CHECK(menu_get_toggle(NULL, NULL, MENU_DISARM_PUMP));
    CHECK(!config_disarm_weapon(3) && config_disarm_weapon(4) && config_disarm_weapon(7));
    return 1;
done:
    return 0;
}

int main(void) {
    wchar_t tmp[MAX_PATH], path[MAX_PATH];
    char dst[sizeof stock + MENU_SCRIPT_ROOM] = {0};
    static const char name[] = "\\data\\menu\\menu.txt";
    unsigned n;
    int result = 1;
    HANDLE lock = INVALID_HANDLE_VALUE;
    DWORD length = GetFullPathNameW(L"build", MAX_PATH, tmp, NULL);
    if (!length || length >= MAX_PATH || !GetTempFileNameW(tmp, L"mnu", 0, path)) return 1;
    CHECK(WritePrivateProfileStringW(L"EnemyReactions", L"Enabled", L"1", path));
    config_load(path);
    g_get_toggle = get_switch;
    g_set_toggle = set_switch;
    g_get_slider = get_slider;
    g_set_slider = set_slider;
    g_menu_size = size_of;
    g_menu_read = copy_of;
    CHECK(menu_size(NULL, NULL, "mods\\menu.txt") == sizeof(stock) - 1 && !reads);
    n = menu_size(NULL, NULL, name);
    CHECK(n > sizeof(stock) && n < sizeof(dst) && reads == 1);
    CHECK(menu_size(NULL, NULL, name) == n && reads == 1);
    menu_read(NULL, NULL, dst, name, sizeof(stock) - 1);
    CHECK(!g_menu.served && reads == 2 && !strcmp(dst, stock));
    menu_reset_toggle(MENU_ENEMIES);
    CHECK(config_enemy_reactions() && !changes && !seen);
    CHECK(!menu_get_toggle(NULL, NULL, MENU_NEAR_ID) && forwarded == 1);
    menu_read(NULL, NULL, dst, "\\DATA\\MENU\\MENU.TXT", n);
    CHECK(g_menu.served && strlen(dst) == n && strstr(dst, "MaxDynamics"));
    const char* wounds = strstr(dst, "Name = \"Wounds\";");
    CHECK(wounds && !strstr(wounds + 1, "Name = \"Wounds\";"));
    CHECK(strstr(dst, "[Toggle]\r\nName = \"Wounds\";") && !strstr(dst, "Wound details") && !strstr(dst, "Blood flow"));
    CHECK(check_forwarding());
    CHECK(check_slider_text());
    unsigned stock_calls = forwarded;
    CHECK(menu_get_toggle(NULL, NULL, MENU_NEAR_ID) && config_near_miss_reactions());
    CHECK(menu_get_slider(NULL, NULL, MENU_IMPULSE_ID) == .5f);
    CHECK(seen == 2 && !changes);
    menu_set_toggle(NULL, NULL, MENU_NEAR_ID, 0x7700);
    CHECK(!config_near_miss_reactions());
    menu_set_toggle(NULL, NULL, MENU_NEAR_ID, 0x7701);
    CHECK(config_near_miss_reactions());
    CHECK(changes == 2 && changed_id == MENU_NEAR_ID && changed_value == 1);
    menu_set_slider(NULL, NULL, MENU_IMPULSE_ID, .54f);
    config_load(path);
    CHECK(config_push(3) == 2.7f && config_near_miss_reactions() && forwarded == stock_calls);
    CHECK(changes == 3 && changed_id == MENU_IMPULSE_ID && changed_value == 2.7f);
    /* Opening a page and echoing its values must not snap manual INI
       edits onto a tick. A failed save must not notify the gameplay code. */
    CHECK(config_menu_set_impulse(2.7135f) && config_menu_set(MENU_JUMP, .923f));
    config_load(path);
    CHECK(config_menu_impulse() == 2.7135f && config_jump_height(0) == .923f);
    char text[24];
    CHECK(menu_slider_text(MENU_IMPULSE_ID, config_menu_impulse(), text, sizeof text) && !strcmp(text, "(2.7135)"));
    CHECK(menu_slider_text(MENU_JUMP, config_jump_height(0), text, sizeof text) && !strcmp(text, "(0.923)"));
    menu_set_slider(NULL, NULL, MENU_IMPULSE_ID, menu_get_slider(NULL, NULL, MENU_IMPULSE_ID));
    menu_set_slider(NULL, NULL, MENU_JUMP, menu_get_slider(NULL, NULL, MENU_JUMP));
    config_load(path);
    CHECK(changes == 3 && config_menu_impulse() == 2.7135f && config_jump_height(0) == .923f);
    lock = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(lock != INVALID_HANDLE_VALUE);
    menu_set_toggle(NULL, NULL, MENU_NEAR_ID, 0);
    menu_set_slider(NULL, NULL, MENU_IMPULSE_ID, 1);
    menu_reset_slider(MENU_IMPULSE_ID);
    menu_reset_toggle(MENU_ENEMIES);
    CHECK(config_enemy_reactions());
    CHECK(changes == 3 && config_near_miss_reactions() && config_menu_impulse() == 2.7135f);
    CHECK(menu_slider_text(MENU_IMPULSE_ID, config_menu_impulse(), text, sizeof text) && !strcmp(text, "(2.7135)"));
    CloseHandle(lock);
    lock = INVALID_HANDLE_VALUE;
    config_load(path);
    CHECK(config_enemy_reactions());
    CHECK(check_controls());
    CHECK(check_slider_resets(path));
    CHECK(check_wound_control(path));
    CHECK(check_disarm_controls(path));
    CHECK(check_toggle_resets(path));
    unsigned last_seen = seen, last_changed = changes;
    /* A replacement menu of the same size as the expanded script must
       neither receive the old script nor route its IDs to our controls. */
    alternate = n;
    CHECK(menu_size(NULL, NULL, name) == n && !g_menu.served);
    menu_read(NULL, NULL, dst, name, n);
    CHECK(reads == 4 && !g_menu.served && !menu_get_toggle(NULL, NULL, MENU_NEAR_ID));
    CHECK(seen == last_seen && changes == last_changed && forwarded == stock_calls + 1);
    printf("Native menu dispatch tests ok: %d controls, %u saved changes\n", MENU_VISIBLE_END - MENU_FIRST, changes);
    result = 0;
done:
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    if (g_menu.data) HeapFree(GetProcessHeap(), 0, g_menu.data);
    if (!DeleteFileW(path)) return 1;
    return result;
}
