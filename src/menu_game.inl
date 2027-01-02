/* Max Payne 1.05, Options. The stock X_MenuToggle and X_MenuSlider send
   these four calls to MaxPayne_MenuMode. The x86 thiscall receiver is in
   ecx. Only the low byte of a toggle argument is defined. */
#include <float.h>
#include "menu_script.h"

typedef unsigned (__fastcall *MenuSizeFn)(void*, void*, const char*);
typedef void (__fastcall *MenuReadFn)(void*, void*, void*, const char*, unsigned);
typedef void (__fastcall *MenuSetSlider)(void*, void*, int, float);
typedef float (__fastcall *MenuGetSlider)(void*, void*, int);
typedef void (__fastcall *MenuSetToggle)(void*, void*, int, unsigned);
typedef unsigned char (__fastcall *MenuGetToggle)(void*, void*, int);
static MenuSizeFn g_menu_size;
static MenuReadFn g_menu_read;
static MenuSetSlider g_set_slider;
static MenuGetSlider g_get_slider;
static MenuSetToggle g_set_toggle;
static MenuGetToggle g_get_toggle;

static struct {
    volatile LONG preparing;
    void* reader;
    char* data;
    unsigned original, length;
    int served;
} g_menu;

static int menu_path(const char* path) {
    if (!path) return 0;
    if (*path == '\\' || *path == '/') ++path;
    return (*path == 'd' || *path == 'D') &&
        (!_stricmp(path, "data\\menu\\menu.txt") || !_stricmp(path, "data/menu/menu.txt"));
}

/* The script reader first queries the length, then allocates that many
   bytes and calls the buffer overload of R_File::load. Keep the requested
   bytes until that read. Recheck the mounted script on the next load. */
static unsigned __fastcall menu_size(void* file, void* edx, const char* path) {
#ifndef MAXDYNAMICS_MENU_TEST
    LONGLONG start = load_active() ? load_ticks() : 0;
#endif
    unsigned n = g_menu_size(file, edx, path);
#ifndef MAXDYNAMICS_MENU_TEST
    if (start) load_add(&g_load_trace.sizes, load_ticks() - start, 0);
#endif
    if (!menu_path(path))
        return n;
    if (InterlockedCompareExchange(&g_menu.preparing, 1, 0) != 0)
        return n;
    if (!g_menu.data || file != g_menu.reader || n != g_menu.original) {
        g_menu.reader = file;
        g_menu.original = n;
        g_menu.length = 0;
        g_menu.served = 0;
        if (g_menu.data)
            HeapFree(GetProcessHeap(), 0, g_menu.data);
        g_menu.data = NULL;
        unsigned capacity = n + MENU_SCRIPT_ROOM;
        char* text = n && n <= 256u * 1024u ?
            (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, capacity) : NULL;
        if (text) {
            g_menu_read(file, NULL, text, path, n);
            g_menu.length = menu_script_insert(text, n, text, capacity);
            if (g_menu.length)
                g_menu.data = text;
            else
                HeapFree(GetProcessHeap(), 0, text);
        }
        game_log("menu: script %u -> %u", n, g_menu.length);
    }
    if (g_menu.length && n == g_menu.original)
        n = g_menu.length;
    InterlockedExchange(&g_menu.preparing, 0);
    return n;
}

static void __fastcall menu_read(void* file, void* edx, void* dest, const char* path, unsigned n) {
    if (n && n == g_menu.length && file == g_menu.reader && menu_path(path) && dest) {
        memcpy(dest, g_menu.data, n);
        HeapFree(GetProcessHeap(), 0, g_menu.data);
        g_menu.data = NULL;
        g_menu.length = 0;
        g_menu.served = 1;
        game_log("menu: Options / MaxDynamics loaded (%d settings)", MENU_VISIBLE_END - MENU_FIRST);
        return;
    }
#ifndef MAXDYNAMICS_MENU_TEST
    if (load_active()) {
        LoadRow* type = load_file_type(path);
        LONGLONG start = load_ticks();
        InnerTimer timer = inner_start(innerRead, start);
        kf_cache_read(g_menu_read, file, edx, dest, path, n);
        LONGLONG end = load_ticks();
        inner_stop(timer, end);
        LONGLONG elapsed = end - start;
        load_add(&g_load_trace.reads, elapsed, n);
        load_add(type, elapsed, n);
        return;
    }
    kf_cache_read(g_menu_read, file, edx, dest, path, n);
#else
    g_menu_read(file, edx, dest, path, n);
#endif
}

static const MenuSettingInfo* menu_control(int id, int slider) {
    const MenuSettingInfo* s = g_menu.served ? menu_setting(id) : NULL;
    if (!s || !!s->ticks != slider) return NULL;
    game_menu_seen();
    return s;
}

static void menu_change(int id, float value, const MenuSettingInfo* s) {
    if (value == config_menu_get(id)) return;
    if (!config_menu_set(id, value)) {
        game_log("menu: could not save %ls.%ls", s->section, s->key);
        return;
    }
    game_menu_changed(id);
    game_log("menu: %ls.%ls=%.2f", s->section, s->key, config_menu_get(id));
}

static unsigned char __fastcall menu_get_toggle(void* self, void* edx, int id) {
    if (!menu_control(id, 0)) return g_get_toggle(self, edx, id);
    return config_switch_available(id) && config_menu_get(id) != 0;
}

static void __fastcall menu_set_toggle(void* self, void* edx, int id, unsigned value) {
    const MenuSettingInfo* s = menu_control(id, 0);
    if (!s) g_set_toggle(self, edx, id, value);
    else if (config_switch_available(id))
        menu_change(id, (unsigned char)value != 0 ? 1.f : 0.f, s);
}

static float menu_position(int id, const MenuSettingInfo* s) {
    return (config_menu_get(id) - s->low) / (s->high - s->low);
}

static float __fastcall menu_get_slider(void* self, void* edx, int id) {
    const MenuSettingInfo* s = menu_control(id, 1);
    return s ? menu_position(id, s) : g_get_slider(self, edx, id);
}

static void menu_reset_slider(int id) {
    const MenuSettingInfo* s = menu_control(id, 1);
    if (s) menu_change(id, s->usual, s);
}

static void menu_reset_toggle(int id) {
    const MenuSettingInfo* s = menu_control(id, 0);
    if (s && config_switch_available(id)) menu_change(id, s->usual, s);
}

static void __fastcall menu_set_slider(void* self, void* edx, int id, float position) {
    const MenuSettingInfo* s = menu_control(id, 1);
    if (!s) {
        g_set_slider(self, edx, id, position);
        return;
    }
    if (!_finite(position) || position == menu_position(id, s)) return;
    /* Arrow keys use 1 / (Ticks - 1). Compute in hundredths so the INI
       keeps exact decimal steps, including 0.05 for jump height. */
    int steps = s->ticks - 1;
    int tick = position <= 0 ? 0 : position >= 1 ? steps : (int)(position * steps + .5f);
    int low = (int)roundf(s->low * 100), high = (int)roundf(s->high * 100);
    menu_change(id, (float)((low + tick * (high - low) / steps) / 100.0), s);
}

#ifndef MAXDYNAMICS_MENU_TEST
static int menu_install(void) {
    /* Virtual slots 0x70..0x7c. Validate both the vtable and the ID
       dispatchers before ever advertising a larger script to the reader. */
    static const unsigned char slider[] = {0x8b,0x44,0x24,0x04,0x48,0x83,0xf8,0x09,0x56,0x8b,0xf1,0x0f,0x87};
    static const unsigned char toggle[] = {0x8b,0x44,0x24,0x04,0x48,0x83,0xf8,0x07,0x77};
    HMODULE rl = GetModuleHandleW(L"rlmfc.dll");
    if (!rl || !g_base) return 0;
    void* size = (void*)GetProcAddress(rl, "?size@R_File@@QAEIPBD@Z");
    void* read = (void*)GetProcAddress(rl, "?load@R_File@@QAEXPAXPBDI@Z");
    void* handlers[4];
    if (!size || !read || !rd(g_base + 0x3cc570, handlers, sizeof handlers) ||
        handlers[0] != g_base + 0x2b410 || handlers[1] != g_base + 0x2b5a0 ||
        handlers[2] != g_base + 0x2b700 || handlers[3] != g_base + 0x2b7b0 ||
        !find_sig(0x2b410, slider, sizeof slider) || !find_sig(0x2b5a0, slider, sizeof slider) ||
        !find_sig(0x2b700, toggle, sizeof toggle) || !find_sig(0x2b7b0, toggle, sizeof toggle))
        return 0;

    /* Partially installed callbacks just forward to the game. Install
       size last so a failed hook can never leave a mismatched buffer. */
    return install_hook(handlers[0], (void*)menu_set_slider, (void**)&g_set_slider) &&
        install_hook(handlers[1], (void*)menu_get_slider, (void**)&g_get_slider) &&
        install_hook(handlers[2], (void*)menu_set_toggle, (void**)&g_set_toggle) &&
        install_hook(handlers[3], (void*)menu_get_toggle, (void**)&g_get_toggle) &&
        install_hook(read, (void*)menu_read, (void**)&g_menu_read) &&
        install_hook(size, (void*)menu_size, (void**)&g_menu_size);
}
#endif
