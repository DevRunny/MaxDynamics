/* Offline checks. Optionally pass a local menu.txt to test it read-only. */
#include "menu_script.h"
#include <stdio.h>
#include <string.h>

#define ROOT "[Menu] { [Properties] Name = \"\";\n"
#define OPTIONS "[Menu]{[Properties]Name=GCID_OPTIONS;\n"
#define BACK "[Back] Name = GCID_BACK; ToolTip = GCID_BACK_TIP; ID = 0;\n"
#define AUDIO "[Menu]{[Properties] name=GCID_SOUND;\n" \
              "[Slider] ID=MENUID_SLIDER_MUSICVOLUME; Ticks=25;\n" \
              "[Menu]{[Properties] Name=GCID_RESTOREDEFAULTS;" BACK "}\n" BACK "}\n"
#define CREDITS "[Menu]{[Properties]Name=GCID_CREDITS;}\n"
#define END BACK "}\n" CREDITS "}"

static const char prefix[] =
    "#include \"menuid.h\"\r\n"
    "#define BG_BITMAP_GENERIC \"menu.tga\"\r\n"
    "// Name=GCID_OPTIONS;\n"
    "/* [Menu] { [Properties] Name=\"MaxDynamics\"; [Back] } */\n"
    "[OnInit] { [Message] String=\"example( \\\"[Back]\\\" );\"; }\n"
    ROOT OPTIONS AUDIO "  ";
static int failures;
#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr, "menu_script_test.c(%d) failed: %s\n", __LINE__, #test); \
    ++failures; } } while (0)

static int consume(const char** cursor, const char* end, const char* expected) {
    size_t count = strlen(expected);
    if ((size_t)(end - *cursor) < count || memcmp(*cursor, expected, count)) {
        fprintf(stderr, "Expected menu fragment: %s\n", expected);
        ++failures;
        return 0;
    }
    *cursor += count;
    return 1;
}

/* Check the native order and the Back buttons for every nested list. */
static void check_pages(const char* text, unsigned bytes) {
    static const char* const names[] = {
        "MaxDynamics", "Enemies", "Disarm weapons", "Bosses", "Shoot dodge", "Knockdowns", "Bodies",
        "Impulse", "More weapons", "General"
    };
    static const int controls[][11] = {
        { 0 },
        { MENU_ENEMIES, MENU_NEAR_ID, MENU_FATAL, MENU_WEAPONS, MENU_HOLD },
        { MENU_DISARM_BERETTA, MENU_DISARM_DUAL_BERETTA, MENU_DISARM_EAGLE, MENU_DISARM_SAWED,
          MENU_DISARM_PUMP, MENU_DISARM_INGRAM, MENU_DISARM_DUAL_INGRAM, MENU_DISARM_COLT,
          MENU_DISARM_JACKHAMMER, MENU_DISARM_SNIPER },
        { MENU_BOSS_FALLS, MENU_BOSS_BLAST, MENU_BOSS_DISARM },
        { MENU_DODGE, MENU_ACTIVE, MENU_DODGE_HEIGHT, MENU_PRONE },
        { MENU_KNOCK_MASTER, MENU_KNOCK, MENU_GRENADE_HIT, MENU_BLAST_ENEMIES, MENU_BLAST_PLAYER,
          MENU_OBJECT_ENEMIES, MENU_OBJECT_PLAYER },
        { MENU_WEIGHT, MENU_GRAVITY, MENU_EXPLOSION_TIME, MENU_MOLOTOV_TIME, MENU_WOUNDS_MASTER },
        { MENU_IMPULSE_ENABLED, MENU_IMPULSE_ID, MENU_LEAD_PIPE, MENU_BAT, MENU_BERETTA,
          MENU_DUAL_BERETTA, MENU_EAGLE, MENU_SAWED, MENU_PUMP, MENU_JACKHAMMER },
        { MENU_INGRAM, MENU_DUAL_INGRAM, MENU_COLT, MENU_SNIPER, MENU_GRENADE, MENU_M79, MENU_MOLOTOV },
        { MENU_JUMP, MENU_FPS, MENU_WORKERS, MENU_LOG }
    };
    static const char back[] = "[Back]\r\nName = GCID_BACK;\r\nToolTip = GCID_BACK_TIP;\r\nID = 0;\r\n}\r\n";
    const char* end = text + bytes;
    int seen[MENU_VISIBLE_END - MENU_FIRST] = {0};
    char expected[512];
    for (unsigned page = 0; page < sizeof(names) / sizeof(*names); ++page) {
        sprintf_s(expected, sizeof expected,
            "[Menu]\r\n{\r\n[Properties]\r\nName = \"%s\";\r\nToolTip = \"", names[page]);
        if (!consume(&text, end, expected)) return;
        const char* tip_end = memchr(text, '"', end - text);
        CHECK(tip_end && tip_end > text);
        if (!tip_end) return;
        text = tip_end;
        char title[48];
        strcpy_s(title, sizeof title, names[page]);
        _strupr_s(title, sizeof title);
        sprintf_s(expected, sizeof expected, "\";\r\nHeadline = \"%s\";\r\n", title);
        if (!consume(&text, end, expected)) return;
        for (int i = 0; controls[page][i]; ++i) {
            int id = controls[page][i];
            const MenuSettingInfo* s = menu_setting(id);
            CHECK(s && s->label && s->tip);
            if (!s || !s->label || !s->tip) return;
            CHECK(*s->label && *s->tip && !strchr(s->label, '"') && !strchr(s->tip, '"'));
            if (id == MENU_WOUNDS_MASTER) {
                CHECK(!strcmp(names[page], "Bodies") && !controls[page][i + 1]);
                CHECK(!s->ticks && !strcmp(s->label, "Wounds"));
                CHECK(strstr(s->tip, "Show wounds") && strstr(s->tip, "clears all marks"));
            }
            if (!strcmp(names[page], "Disarm weapons")) {
                int impulse = id == MENU_DISARM_SNIPER ? MENU_SNIPER : MENU_BERETTA + (id - MENU_DISARM_BERETTA);
                CHECK(!s->ticks && !strcmp(s->label, menu_setting(impulse)->label));
            }
            ++seen[id - MENU_FIRST];
            int n = sprintf_s(expected, sizeof expected,
                "[%s]\r\nName = \"%s\";\r\nToolTip = \"%s Right-click to reset.\";\r\nID = %d;\r\n",
                s->ticks ? "Slider" : "Toggle", s->label, s->tip, id);
            if (s->ticks)
                sprintf_s(expected + n, sizeof expected - n, "Ticks = %d;\r\n", s->ticks);
            if (!consume(&text, end, expected)) return;
        }
        if (!page || !strcmp(names[page], "Enemies") || !strcmp(names[page], "Impulse")) continue;
        int backs = (!strcmp(names[page], "Disarm weapons") || !strcmp(names[page], "More weapons")) ? 2 : 1;
        for (int i = 0; i < backs; ++i)
            if (!consume(&text, end, back)) return;
    }
    CHECK(consume(&text, end, back) && text == end);
    CHECK(MENU_VISIBLE_END - MENU_FIRST == 55 && MENU_VISIBLE_END == MENU_WOUNDS_MASTER + 1);
    for (int id = MENU_FIRST; id < MENU_VISIBLE_END; ++id)
        CHECK(seen[id - MENU_FIRST] == 1);
}

static void check_insert(void) {
    char source[sizeof(prefix) - 1 + sizeof(END) - 1];
    static char output[sizeof(source) + MENU_SCRIPT_ROOM + 1], inplace[sizeof(output)];
    unsigned n, at = sizeof(prefix) - 1;
    memcpy(source, prefix, at);
    memcpy(source + at, END, sizeof(END) - 1);
    n = menu_script_insert(source, sizeof(source), NULL, 0);
    CHECK(n > sizeof(source) && n < sizeof(output));
    if (n <= sizeof(source) || n >= sizeof(output)) return;
    printf("Menu pages use %u of %u bytes\n", n - (unsigned)sizeof(source), (unsigned)MENU_SCRIPT_ROOM);
    memset(output, 'x', sizeof(output));
    CHECK(!menu_script_insert(source, sizeof(source), output, n - 1));
    memset(inplace, 'x', sizeof(inplace));
    CHECK(!memcmp(output, inplace, sizeof(output)));
    CHECK(menu_script_insert(source, sizeof(source), output, sizeof(output)) == n);
    CHECK(output[n] == 0 && !memcmp(output, prefix, at));
    CHECK(!memcmp(output + n - (sizeof(END) - 1), END, sizeof(END)));
    check_pages(output + at, n - sizeof(source));
    CHECK(!strstr(output, "Apply"));
    memcpy(inplace, source, sizeof(source));
    CHECK(menu_script_insert(inplace, sizeof(source), inplace, n) == n);
    CHECK(!memcmp(inplace, output, n) && inplace[n] == 'x');
    CHECK(!menu_script_insert(inplace, n, inplace, sizeof(inplace)));
    CHECK(!memcmp(inplace, output, n) && inplace[n] == 'x');
}

static void check_rejected(void) {
    static const char* const invalid[] = {
        ROOT OPTIONS AUDIO "}" CREDITS "}",                 /* only nested Back */
        ROOT OPTIONS AUDIO BACK BACK "}" CREDITS "}",       /* duplicate footer */
        ROOT OPTIONS AUDIO BACK "}[Item]{}" CREDITS "}",    /* wrong sibling */
        ROOT OPTIONS AUDIO BACK "}" CREDITS CREDITS "}",
        ROOT OPTIONS AUDIO AUDIO END,
        ROOT OPTIONS OPTIONS AUDIO END "}",
        ROOT OPTIONS "Name=\"Extra\";" AUDIO END,
        ROOT OPTIONS AUDIO "[Back] Name=GCID_BACK; ToolTip=GCID_BACK_TIP; ID=1;}" CREDITS "}",
        ROOT "[Menu]{[Properties]Name=\"maxdynamics\";}" OPTIONS AUDIO END,
        ROOT "[Toggle]id=101;" OPTIONS AUDIO END,
        ROOT "[Slider]ID=102;" OPTIONS AUDIO END,
        ROOT "[Slider]ID=139;" OPTIONS AUDIO END,
        ROOT OPTIONS "/*" AUDIO "*/" END,
        ROOT OPTIONS AUDIO END "/*",
        ROOT OPTIONS AUDIO END ROOT OPTIONS AUDIO END,
        "#define BG_BITMAP_TEST",
        "#include \"unknown.h\"\n" ROOT OPTIONS AUDIO END
    };
    const char valid[] = ROOT OPTIONS AUDIO END;
    unsigned i;
    CHECK(!menu_script_insert(NULL, 12, NULL, 0));
    CHECK(!menu_script_insert(valid, ~0u, NULL, 0));
    CHECK(!menu_script_insert(valid, sizeof(valid), NULL, 0));  /* embedded NUL */
    CHECK(!menu_script_insert(valid, sizeof(valid) - 1, NULL, 1));
    for (i = 0; i < sizeof(valid) - 1; ++i)
        CHECK(!menu_script_insert(valid, i, NULL, 0));
    for (i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i)
        CHECK(!menu_script_insert(invalid[i], (unsigned)strlen(invalid[i]), NULL, 0));
}

static void check_local(const char* path) {
    static char input[256 * 1024 + 1], output[sizeof(input) + MENU_SCRIPT_ROOM];
    FILE* file = NULL;
    unsigned size, n, at = 0;
    if (fopen_s(&file, path, "rb")) {
        CHECK(file != NULL);
        return;
    }
    size = (unsigned)fread(input, 1, sizeof(input), file);
    CHECK(!ferror(file));
    fclose(file);
    n = menu_script_insert(input, size, output, sizeof(output));
    CHECK(n > size);
    if (n <= size) return;
    while (at < size && input[at] == output[at]) ++at;
    /* [Back] and [Menu] share an opening bracket. */
    if (at && input[at - 1] == '[') --at;
    CHECK(size - at >= 6 && !memcmp(input + at, "[Back]", 6));
    CHECK(!memcmp(input + at, output + at + (n - size), size - at));
    check_pages(output + at, n - size);
    CHECK(!menu_script_insert(output, n, NULL, 0));
    printf("Menu script: %u bytes, inserted %u at %u\n", size, n - size, at);
}

int main(int argc, char** argv) {
    check_insert();
    check_rejected();
    if (argc > 1) check_local(argv[1]);
    printf("Menu script tests: %d failures\n", failures);
    return failures != 0;
}
