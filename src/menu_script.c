#include "menu_script.h"
#include <string.h>

#include <stdarg.h>
#include <stdio.h>

/* Keep the weapon list within the original menu's vertical space. Back
   from More weapons returns to the first half, alongside the master. */
typedef struct MenuPage {
    const char* name;
    const char* tip;
    int controls[11];
    const struct MenuPage* next;
} MenuPage;

static const MenuPage more_weapons = {
    "More weapons", "Hit force for SMGs, rifles and explosives.",
    { MENU_INGRAM, MENU_DUAL_INGRAM, MENU_COLT, MENU_SNIPER, MENU_GRENADE, MENU_M79, MENU_MOLOTOV }, NULL
};

static const MenuPage disarm_weapons = {
    "Disarm weapons", "Choose which guns can disarm enemies. Requires Weapon physics.",
    { MENU_DISARM_BERETTA, MENU_DISARM_DUAL_BERETTA, MENU_DISARM_EAGLE, MENU_DISARM_SAWED,
      MENU_DISARM_PUMP, MENU_DISARM_INGRAM, MENU_DISARM_DUAL_INGRAM, MENU_DISARM_COLT,
      MENU_DISARM_JACKHAMMER, MENU_DISARM_SNIPER }, NULL
};

static const MenuPage pages[] = {
    { "Enemies", "Hit reactions, disarming and weapon pickups.",
      { MENU_ENEMIES, MENU_NEAR_ID, MENU_FATAL, MENU_WEAPONS, MENU_HOLD }, &disarm_weapons },
    { "Bosses", "Knock bosses down with bullets or explosions, or disarm them.",
      { MENU_BOSS_FALLS, MENU_BOSS_BLAST, MENU_BOSS_DISARM }, NULL },
    { "Shoot dodge", "How Max jumps, hits walls and fires from the ground.",
      { MENU_DODGE, MENU_ACTIVE, MENU_DODGE_HEIGHT, MENU_PRONE }, NULL },
    { "Knockdowns", "Falls from body contact, direct grenade hits and explosions.",
      { MENU_KNOCK_MASTER, MENU_KNOCK, MENU_GRENADE_HIT, MENU_BLAST_ENEMIES,
        MENU_BLAST_PLAYER, MENU_OBJECT_ENEMIES, MENU_OBJECT_PLAYER }, NULL },
    { "Bodies", "Weight, gravity, death animation length and wounds.",
      { MENU_WEIGHT, MENU_GRAVITY, MENU_EXPLOSION_TIME, MENU_MOLOTOV_TIME, MENU_WOUNDS_MASTER }, NULL },
    { "Impulse", "Adjust hit force for all weapons or for each weapon separately.",
      { MENU_IMPULSE_ENABLED, MENU_IMPULSE_ID, MENU_LEAD_PIPE, MENU_BAT, MENU_BERETTA,
        MENU_DUAL_BERETTA, MENU_EAGLE, MENU_SAWED, MENU_PUMP, MENU_JACKHAMMER }, &more_weapons },
    { "General", "Regular jumps, high frame rates, physics workers and logging.",
      { MENU_JUMP, MENU_FPS, MENU_WORKERS, MENU_LOG }, NULL }
};

typedef struct { char text[MENU_SCRIPT_ROOM]; unsigned size; } Page;

static int append(Page* page, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int n = _vsnprintf_s(page->text + page->size, sizeof(page->text) - page->size, _TRUNCATE, format, args);
    va_end(args);
    if (n < 0) return 0;
    page->size += n;
    return 1;
}

static int open_page(Page* page, const char* name, const char* tip) {
    char title[48];
    if (strcpy_s(title, sizeof title, name) || _strupr_s(title, sizeof title)) return 0;
    return append(page, "[Menu]\r\n{\r\n[Properties]\r\nName = \"%s\";\r\n"
        "ToolTip = \"%s\";\r\nHeadline = \"%s\";\r\n", name, tip, title);
}

static const char back_item[] =
    "[Back]\r\nName = GCID_BACK;\r\nToolTip = GCID_BACK_TIP;\r\nID = 0;\r\n}\r\n";

static int add_control(Page* page, int id) {
    const MenuSettingInfo* s = menu_setting(id);
    if (!s || !append(page, "[%s]\r\nName = \"%s\";\r\nToolTip = \"%s Right-click to reset.\";\r\nID = %d;\r\n",
                      s->ticks ? "Slider" : "Toggle", s->label, s->tip, id)) return 0;
    return !s->ticks || append(page, "Ticks = %d;\r\n", s->ticks);
}

static int add_page(Page* page, const MenuPage* menu) {
    if (!open_page(page, menu->name, menu->tip)) return 0;
    for (unsigned i = 0; i < sizeof menu->controls / sizeof *menu->controls && menu->controls[i]; ++i)
        if (!add_control(page, menu->controls[i])) return 0;
    if (menu->next && !add_page(page, menu->next)) return 0;
    return append(page, back_item);
}

static int make_pages(Page* page) {
    page->size = 0;
    if (!open_page(page, "MaxDynamics", "Changes take effect in game and save automatically.")) return 0;
    for (unsigned p = 0; p < sizeof(pages) / sizeof(*pages); ++p)
        if (!add_page(page, &pages[p])) return 0;
    return append(page, back_item);
}

typedef struct { const char *p, *end; } Reader;
typedef struct { const char* text; unsigned length; } Token;

/* R_File returns a byte count, with no promise of a terminator. Keep quoted
   commands and commented-out menu branches out of the structural checks. */
static Token next(Reader* r) {
    Token t = { NULL, 0 };
    const char* p = r->p;
    const char* end = r->end;
    for (;;) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
        if (end - p < 2 || *p != '/') break;
        if (p[1] == '/') {
            while (p < end && *p != '\r' && *p != '\n') ++p;
        } else if (p[1] == '*') {
            p += 2;
            while (end - p >= 2 && !(p[0] == '*' && p[1] == '/')) ++p;
            if (end - p < 2) return t;
            p += 2;
        } else break;
    }
    if (p < end) {
        const char* start = p++;
        if (*start == '"' || *start == '[') {
            char stop = *start == '"' ? '"' : ']';
            while (p < end && *p != stop) {
                if (*p == '\r' || *p == '\n') return t;
                if (*p == '\\' && stop == '"' && end - p >= 2 && p[1] == '"') ++p;
                ++p;
            }
            if (p == end) return t;
            ++p;
        } else if (!strchr("{}=;#", *start)) {
            while (p < end && !strchr(" \t\r\n{}[]=;#\"/", *p)) ++p;
        }
        t.length = (unsigned)(p - start);
        r->p = p;
        t.text = start;
    } else {
        t.text = end;
    }
    return t;
}

static int is(Token t, const char* s) {
    return t.length == strlen(s) && !_strnicmp(t.text, s, t.length);
}

static int take(Reader* r, const char* pattern) {
    Reader expected = { pattern, pattern + strlen(pattern) };
    while (expected.p < expected.end) {
        Token key = next(&expected), value = next(r);
        if (!key.length || key.length != value.length ||
            _strnicmp(key.text, value.text, key.length)) return 0;
    }
    return 1;
}

static int stock_directive(Reader* r) {
    Token directive = next(r), key = next(r);
    if (is(directive, "include"))
        return is(key, "\"menuid.h\"") || is(key, "\"..\\database\\stringdefines.h\"");
    if (is(directive, "define") && key.length > 10 && !_strnicmp(key.text, "BG_BITMAP_", 10)) {
        Token value = next(r);
        return value.length && *value.text == '"';
    }
    return 0;
}

/* Recognize the stock data file, without trying to expand a mod's macros.
   The only literal control ID in the stock script is zero. */
static const char* insertion_point(Reader r) {
    enum { BEFORE, OPTIONS, AUDIO, CREDITS } phase = BEFORE;
    unsigned depth = 0;
    int root = 0, named = 0;
    const char* back = NULL;
    for (;;) {
        Token t = next(&r);
        if (!t.length)
            return t.text == r.end && !depth && phase == CREDITS ? back : NULL;
        if (root && !depth) return NULL;
        if (*t.text == '[') named = 0;
        if (is(t, "#")) {
            if (depth || !stock_directive(&r)) return NULL;
        } else if (is(t, "[Menu]")) {
            Token name;
            if (!depth) root = 1;
            if (++depth > 16 || !take(&r, "{ [Properties] Name =")) return NULL;
            name = next(&r);
            if (!name.length || !take(&r, ";")) return NULL;
            named = 1;
            if (is(name, "GCID_OPTIONS")) {
                if (!root || depth != 2 || phase != BEFORE) return NULL;
                phase = OPTIONS;
            } else if (is(name, "GCID_SOUND")) {
                if (depth != 3 || phase != OPTIONS) return NULL;
                phase = AUDIO;
            } else if (is(name, "GCID_CREDITS") || is(name, "\"MaxDynamics\"") ||
                       is(name, "MaxDynamics")) return NULL;
        } else if (is(t, "[Item]") || is(t, "[OnInit]")) {
            if (is(t, "[OnInit]") ? depth != 0 : !depth) return NULL;
            if (!take(&r, "{") || ++depth > 16) return NULL;
        } else if (is(t, "}")) {
            if (!depth || (depth == 2 && phase == OPTIONS)) return NULL;
            --depth;
            /* Closing Audio. Require the exact Options footer and its next
               sibling. Back buttons inside Audio or Restore Defaults differ
               in depth, even though their text may match the footer. */
            if (phase == AUDIO && depth == 2) {
                t = next(&r);
                back = t.text;
                if (!is(t, "[Back]") ||
                    !take(&r, "Name = GCID_BACK; ToolTip = GCID_BACK_TIP; ID = 0; }"
                              "[Menu] { [Properties] Name = GCID_CREDITS;")) return NULL;
                phase = CREDITS;
                named = 1;
            }
        } else if (*t.text == '[') {
            if (is(t, "[Properties]") || (phase == OPTIONS && depth == 2 && is(t, "[Back]")))
                return NULL;
        } else {
            Token v;
            if (!take(&r, "=")) return NULL;
            v = next(&r);
            if (!v.length || is(v, ";")) return NULL;
            if (is(t, "ID")) {
                if (!is(v, "0") && (v.length <= 7 || _strnicmp(v.text, "MENUID_", 7))) return NULL;
                if (!take(&r, ";")) return NULL;
            } else {
                if (is(t, "Name")) {
                    if (named || is(v, "GCID_OPTIONS") || is(v, "GCID_SOUND") ||
                        is(v, "GCID_CREDITS") || is(v, "\"MaxDynamics\"")) return NULL;
                    named = 1;
                }
                while (!is(v, ";")) {
                    if (!v.length || *v.text == '[' || is(v, "{") || is(v, "}") || is(v, "="))
                        return NULL;
                    v = next(&r);
                }
            }
        }
    }
}

unsigned menu_script_insert(const char* source, unsigned size, char* dest, unsigned capacity) {
    Page page;
    unsigned extra;
    const char* back;
    unsigned at;
    Reader r;
    if (!source || !size || size > 256u * 1024u || memchr(source, 0, size)) return 0;
    r.p = source;
    r.end = source + size;
    back = insertion_point(r);
    if (!back || !make_pages(&page)) return 0;
    extra = page.size;
    if (!dest) return capacity ? 0 : size + extra;
    if (capacity < size + extra) return 0;
    at = (unsigned)(back - source);
    if (dest != source) memmove(dest, source, size);
    memmove(dest + at + extra, dest + at, size - at);
    memcpy(dest + at, page.text, extra);
    if (capacity > size + extra) dest[size + extra] = 0;
    return size + extra;
}
