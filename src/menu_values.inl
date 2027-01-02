/* Numeric slider labels and right-click resets in the 1.05 Options menu.
   X_Menu updates all its rows, then applies the highlighted font. Read
   the final label and track after that pass. Separate P_Text objects
   leave the stock label widths, hit tests and slider travel intact. */
typedef void (__fastcall *MenuPageTick)(void*, void*, float);
typedef void (__fastcall *MenuPageHide)(void*, void*, unsigned);
typedef void (__fastcall *MenuLabelBounds)(float*, float*, void*);
typedef void* (__fastcall *MenuTextCtor)(void*, void*, void*, int);
typedef void (__fastcall *MenuTextArg)(void*, void*, const void*);
typedef void (__fastcall *MenuTextPos)(void*, void*, float, float);
typedef void (__fastcall *MenuTextShow)(void*, void*, int);
typedef void* (__fastcall *MenuTextParent)(void*, void*);

static struct {
    MenuTextCtor create;
    ThisFn destroy;
    MenuTextArg print, font, color;
    MenuTextPos position;
} g_menu_text;
static MenuPageTick g_page_tick;
static MenuPageHide g_page_hide;
static MenuLabelBounds g_menu_bounds;
static ThisFn g_slider_destroy;

enum { kSliderTable = 0x3d4c0c, kToggleTable = 0x3d4c4c, kPageRows = 12 }; /* 10 settings, submenu, Back */
typedef struct MenuValue {
    /* Placement construction, paired with the non-deleting P_Text destructor.
       The game allocates 0x190 bytes for a menu label (see menu_values_install). */
    __declspec(align(16)) unsigned char text[0x190];
    void* slider;
    float value;
} MenuValue;
static MenuValue g_menu_values[kPageRows];
static void* g_values_page;
static const void* g_menu_mouse_slot;

static void menu_value_drop(MenuValue* v) {
    if (!v->slider) return;
    v->slider = NULL;
    void** table = *(void***)v->text;
    /* Same parent and pending-container checks as X_MenuItem teardown. */
    if (((MenuTextParent)table[1])(v->text, NULL) || rd_ptr(v->text, 0xf4))
        ((ThisFn)table[3])(v->text, NULL);
    g_menu_text.destroy(v->text, NULL);
}

static void menu_values_clear(void) {
    if (!g_values_page) return;
    for (int i = 0; i < kPageRows; ++i) menu_value_drop(&g_menu_values[i]);
    g_values_page = NULL;
}

static void __fastcall menu_page_hide(void* page, void* edx, unsigned next) {
    if (g_values_page == page) menu_values_clear();
    g_page_hide(page, edx, next);
}

static void __fastcall menu_slider_destroy(void* slider, void* edx) {
    /* The menu may be destroyed without a final page transition. */
    if (g_values_page)
        for (int i = 0; i < kPageRows; ++i)
            if (g_menu_values[i].slider == slider) menu_value_drop(&g_menu_values[i]);
    g_slider_destroy(slider, edx);
}

static int menu_value_sync(MenuValue* v, unsigned char* row, void* mode, void* scene) {
    int id;
    float x, y, width;
    if (!row || rd_ptr(row, 0) != g_base + kSliderTable ||
        rd_ptr(row, 8) != mode || !rd(row + 0x0c, &id, sizeof id)) return 0;
    const MenuSettingInfo* s = menu_setting(id);
    if (!s || !s->ticks) return 0;
    unsigned char* label = rd_ptr(row, 4);
    unsigned char* bar = rd_ptr(row, 0x21);
    void* font = rd_ptr(label, 0x168);
    if (!font || !bar || !rd(bar + 0x188, &x, 4) || !rd(bar + 0x18c, &y, 4) ||
        !rd(bar + 0x144, &width, 4) || !_finite(x) || !_finite(y) ||
        !(width > 0 && width <= 640)) return 0;

    float value = config_menu_get(id);
    int fresh = v->slider != row;
    if (fresh || v->value != value) {
        char number[24];
        if (!menu_slider_text(id, value, number, sizeof number)) return 0;
        if (fresh) {
            menu_value_drop(v);
            g_menu_text.create(v->text, NULL, font, 1); /* left edge, vertically centred */
            memcpy(v->text + 0x110, label + 0x110, 4); /* UI draw priority */
            v->slider = row;
        }
        g_menu_text.print(v->text, NULL, number);
        v->value = value;
    }
    g_menu_text.font(v->text, NULL, font);
    g_menu_text.color(v->text, NULL, label + 0x17c);
    g_menu_text.position(v->text, NULL, x + width + 8.f, y);
    if (fresh) {
        void** table = *(void***)v->text;
        ((MenuTextArg)table[2])(v->text, NULL, scene);
        ((MenuTextShow)table[4])(v->text, NULL, 1);
    }
    return 1;
}

/* The track is left-aligned. Markers and toggle icons are centred. */
static int menu_sprite_hit(unsigned char* sprite, int centred, const float cursor[2]) {
    float pos[2], size[2];
    if (!sprite || !rd(sprite + 0x188, pos, sizeof pos) || !rd(sprite + 0x144, size, sizeof size) ||
        !(size[0] > 0 && size[0] <= 640 && size[1] > 0 && size[1] <= 480)) return 0;
    float left = centred ? pos[0] - size[0] * .5f : pos[0];
    return cursor[0] >= left && cursor[0] <= left + size[0] &&
           fabsf(cursor[1] - pos[1]) <= size[1] * .5f;
}

static int menu_toggle_id(unsigned char* row, void* mode) {
    int id;
    if (!row || rd_ptr(row, 0) != g_base + kToggleTable || rd_ptr(row, 8) != mode ||
        !rd(row + 0x0c, &id, sizeof id)) return 0;
    const MenuSettingInfo* s = menu_setting(id);
    return s && !s->ticks ? id : 0;
}

/* X_Menu checks the visible icon first, then the actual bounds of the
   label. Use its own text measurement so highlight and font size match. */
static int menu_toggle_label_hit(unsigned char* label, const float cursor[2]) {
    float lo[2], hi[2];
    if (!g_menu_bounds || !rd_ptr(label, 0x168)) return 0;
    g_menu_bounds(lo, hi, label);
    return cursor[0] >= lo[0] && cursor[0] <= hi[0] &&
           cursor[1] >= lo[1] && cursor[1] <= hi[1];
}

static void menu_right_click(unsigned char* page) {
    /* The game skips its mouse-move handler for a stationary right click.
       Button records have stride 15, with a one-frame press byte at +8.
       Never consume input or interrupt a left-button drag. */
    unsigned char* mouse = rd_ptr(g_menu_mouse_slot, 0);
    unsigned char* buttons = rd_ptr(mouse, 0x49);
    unsigned char pressed, left, held;
    int count;
    if (!buttons || !rd(mouse + 0x2d, &count, 4) || count < 2 ||
        !rd(buttons + 15 + 8, &pressed, 1) || !pressed ||
        !rd(buttons + 8, &left, 1) || left || !rd(mouse + 0x15, &held, 1) || (held & 0x80))
        return;

    unsigned char* mode = rd_ptr(page, 8);
    unsigned char* pointer = rd_ptr(mode, 0x9e);
    void* rows = rd_ptr(page, 0x26);
    float cursor[2];
    if (!pointer || !rows || rd_ptr(mode, 0x8e) != page ||
        !rd(pointer + 0x188, cursor, sizeof cursor) || !rd(page + 0x22, &count, 4) ||
        count < 1 || count > kPageRows) return;
    int label_id = 0;
    for (int i = 0; i < count; ++i) {
        unsigned char* row = rd_ptr(rows, i * 4);
        if (!row) continue;
        if (row == g_menu_values[i].slider && rd_ptr(row, 0) == g_base + kSliderTable &&
            rd_ptr(row, 8) == mode) {
            if (menu_sprite_hit(rd_ptr(row, 0x21), 0, cursor) ||
                menu_sprite_hit(rd_ptr(row, 0x25), 1, cursor)) {
                int id;
                if (rd(row + 0x0c, &id, sizeof id)) menu_reset_slider(id);
                return;
            }
            continue;
        }

        int id = menu_toggle_id(row, mode);
        if (!id || !config_switch_available(id)) continue;
        unsigned char* label = rd_ptr(row, 4);
        unsigned char enabled, visible;
        if (!label || !rd(row + 0x10, &enabled, 1) || !enabled ||
            !rd(label + 0xe0, &visible, 1) || !(visible & 1)) continue;
        int icon = config_menu_get(id) ? 0x21 : 0x25;
        if (menu_sprite_hit(rd_ptr(row, icon), 1, cursor)) {
            menu_reset_toggle(id);
            return;
        }
        if (!label_id && menu_toggle_label_hit(label, cursor)) label_id = id;
    }
    if (label_id) menu_reset_toggle(label_id);
}

static void __fastcall menu_page_tick(void* page, void* edx, float dt) {
    /* Only the page already on screen can receive a click. Reset before
       the stock pass so both the marker and its number move this frame. */
    if (g_menu.served && g_values_page && g_values_page == page)
        menu_right_click(page);
    g_page_tick(page, edx, dt);
    if (!g_menu.served) {
        menu_values_clear();
        return;
    }
    unsigned char* mode = rd_ptr(page, 8);
    if (!mode || rd_ptr(mode, 0x8e) != page) return; /* switch inside the original call */
    if (page != g_values_page) menu_values_clear();
    int count = 0;
    void* scene = rd_ptr(mode, 0x12e);
    void* rows = rd_ptr(page, 0x26);
    if (!scene || !rows || !rd((unsigned char*)page + 0x22, &count, 4) ||
        count < 1 || count > kPageRows) {
        menu_values_clear();
        return;
    }
    /* Enemies, Bosses, Knockdowns and Disarm weapons contain only
       toggles. They still need a visible page for the next mouse press. */
    int active = 0;
    for (int i = 0; i < kPageRows; ++i) {
        MenuValue* v = &g_menu_values[i];
        unsigned char* row = i < count ? rd_ptr(rows, i * 4) : NULL;
        if (row && menu_value_sync(v, row, mode, scene))
            active = 1;
        else {
            menu_value_drop(v);
            if (!active && menu_toggle_id(row, mode)) active = 1;
        }
    }
    g_values_page = active ? page : NULL;
}

static int menu_values_install(HMODULE e2) {
    /* Optional. Verify the packed row layout, label allocation and engine
       ABI before hooking. Install the producer last so the controls can
       still work normally if a different engine lacks these entry points. */
    static const unsigned char tick[] = {0x56,0x8b,0xf1,0x8b,0x46,0x22,0x57,0x33,0xff,0x85,0xc0,0x7e,0x49,0x8b,0x46,0x26};
    static const unsigned char hide[] = {0x56,0x8b,0xf1,0x8b,0x46,0x22,0x57,0x33,0xff,0x85,0xc0,0x7e,0x13,0x8b,0x46,0x26};
    static const unsigned char destroy[] = {0x6a,0xff,0x68,0x38,0x2e,0x7b,0x00,0x64,0xa1};
    static const unsigned char alloc[] = {0x68,0x90,0x01,0,0,0x81,0xc6,0xa2,0,0,0};
    static const unsigned char bar[] = {0x83,0xec,0x0c,0x56,0x8b,0xf1,0x8b,0x4e,0x08,0xd9,0x81,0x12,1,0,0,0x8b,0x46,0x21};
    void* update = find_sig(0x235be0, tick, sizeof tick);
    void* leave = find_sig(0x235d90, hide, sizeof hide);
    void* release = find_sig(0x2387d0, destroy, sizeof destroy);
    if (!update || !leave || !release || !find_sig(0x2367ee, alloc, sizeof alloc) ||
        !find_sig(0x238c30, bar, sizeof bar) ||
        rd_ptr(g_base + kSliderTable, 0x30) != g_base + 0x238c30) return 0;

    g_menu_text.create = (MenuTextCtor)GetProcAddress(e2, "??0P_Text@@QAE@PAVP_Font@@W4ReferencePoint@0@@Z");
    g_menu_text.destroy = (ThisFn)GetProcAddress(e2, "??1P_Text@@UAE@XZ");
    g_menu_text.print = (MenuTextArg)GetProcAddress(e2, "?print@P_Text@@QAEXPBD@Z");
    g_menu_text.font = (MenuTextArg)GetProcAddress(e2, "?setFont@P_Text@@QAEXPAVP_Font@@@Z");
    g_menu_text.color = (MenuTextArg)GetProcAddress(e2, "?setColor@P_Text@@QAEXABVG_FColor@@@Z");
    g_menu_text.position = (MenuTextPos)GetProcAddress(e2, "?setPosition@P_Text@@QAEXMM@Z");
    if ((unsigned char*)g_menu_text.create != (unsigned char*)e2 + 0x33f0 ||
        !g_menu_text.destroy || !g_menu_text.print || !g_menu_text.font ||
        !g_menu_text.color || !g_menu_text.position) return 0;

    /* Check the 1.05 mouse accessor, press lookup and cursor sprite
       separately. A mismatch must not disable the numeric labels. */
    static const unsigned char mouse[] = {0xa1,0xe8,0xc2,0x8a,0,0xc3};
    static const unsigned char press[] = {0x8b,0x4f,0x49,0x8d,0x04,0x76,0x8d,0x04,0x80,0x03,0xc8,0xe8,0x3b,0xdc,0x06,0};
    static const unsigned char cursor[] = {0x8b,0x87,0x9e,0,0,0,0x8b,0x90,0x8c,1,0,0,0x05,0x88,1,0,0};
    if (find_sig(0x116d80, mouse, sizeof mouse) && find_sig(0x119555, press, sizeof press) &&
        find_sig(0x231568, cursor, sizeof cursor))
        g_menu_mouse_slot = g_base + 0x4ac2e8;
    static const unsigned char bounds[] = {0x55,0x8b,0xec,0x83,0xec,0x1c,0x53,0x56,0x8b,0x75,8,0x57,
        0x8d,0x45,0xe4,0x8b,0xd9,0x50,0x8b,0xce,0x8b,0xfa,0xff,0x15,0x10,0xa7,0x7c,0};
    if (rd_ptr(g_base + kToggleTable, 0x2c) == g_base + 0x2390c0)
        g_menu_bounds = (MenuLabelBounds)find_sig(0x235980, bounds, sizeof bounds);
    return install_hook(release, (void*)menu_slider_destroy, (void**)&g_slider_destroy) &&
        install_hook(leave, (void*)menu_page_hide, (void**)&g_page_hide) &&
        install_hook(update, (void*)menu_page_tick, (void**)&g_page_tick);
}
