#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "config.h"

static const char kDefaults[] =
    "; MaxDynamics settings. Changes in Options > MaxDynamics apply immediately.\r\n"
    "; Restart the game after editing this file by hand.\r\n"
    "\r\n"
    "[Log]\r\n"
    "; 1 writes MaxDynamics.log to the game folder, 0 turns it off.\r\n"
    "Enabled=0\r\n"
    "\r\n"
    "[PhysicsFixes]\r\n"
    "; Jolt helpers for crowded scenes. -1 auto, 0 game thread only, 1 or 2 helpers.\r\n"
    "WorkerThreads=-1\r\n"
    "; Stabilize jumps and shoot dodges above 60 FPS without a frame cap. 0 turns it off.\r\n"
    "HighFPSFix=1\r\n"
    "; Height multipliers for Max at any FPS. From 0.25 to 2.0, 1.0 is original.\r\n"
    "JumpHeight=1.0\r\n"
    "ShootDodgeHeight=2.0\r\n"
    "\r\n"
    "[WeaponPhysics]\r\n"
    "; 1 enables weapon drops, disarming, ammo tracking, enemy pickups and melee attacks.\r\n"
    "Enabled=0\r\n"
    "; Allow a brief grip after death. Also requires EnemyReactions.\r\n"
    "HoldWeaponOnDeath=1\r\n"
    "\r\n"
    "[DisarmWeapons]\r\n"
    "; Guns that can disarm enemies. Requires WeaponPhysics. Arm hits also need EnemyReactions.\r\n"
    "Beretta=1\r\n"
    "DualBeretta=1\r\n"
    "DesertEagle=1\r\n"
    "SawedOff=0\r\n"
    "PumpShotgun=0\r\n"
    "Ingram=0\r\n"
    "DualIngram=0\r\n"
    "ColtCommando=0\r\n"
    "Jackhammer=0\r\n"
    "Sniper=1\r\n"
    "\r\n"
    "[EnemyReactions]\r\n"
    "; 1 enables physical hit reactions, balance and wound guarding for enemies.\r\n"
    "Enabled=0\r\n"
    "; Flinch when bullets pass close to the head or shoulders or hit a nearby surface.\r\n"
    "NearMissReactions=1\r\n"
    "; A dying enemy may finish a step or brace against a wall.\r\n"
    "FatalReactions=1\r\n"
    "\r\n"
    "[Bosses]\r\n"
    "; Bullets can knock bosses down. Requires EnemyReactions.\r\n"
    "BulletKnockdowns=0\r\n"
    "; Apply the enemy blast settings in [Knockdown] to bosses too.\r\n"
    "BlastKnockdowns=1\r\n"
    "; Allow disarming bosses. Arm hits also require EnemyReactions.\r\n"
    "; Requires WeaponPhysics for both weapon and arm hits.\r\n"
    "Disarm=0\r\n"
    "\r\n"
    "[ShootDodge]\r\n"
    "; 1 makes Max brace and bounce slightly off walls and furniture in slow motion.\r\n"
    "Enabled=0\r\n"
    "; 1 uses a motor-driven Jolt ragdoll on impact. Requires Enabled=1 above.\r\n"
    "ActiveRagdoll=0\r\n"
    "; 1 lets Max keep firing from the ground if you hold fire as he lands.\r\n"
    "; Works even with shoot dodge collisions off.\r\n"
    "ProneFire=0\r\n"
    "\r\n"
    "[Knockdown]\r\n"
    "; 0 turns off all six knockdown settings below. Their values stay saved.\r\n"
    "MasterEnabled=1\r\n"
    "; 1 lets Max knock enemies down by jumping, diving, rolling or being thrown into them by a blast.\r\n"
    "; Contact deals no extra damage.\r\n"
    "Enabled=0\r\n"
    "; 1 also knocks enemies down on a direct hit from Max's hand grenade, before it explodes.\r\n"
    "GrenadeImpact=0\r\n"
    "; Independent blast reactions for survivors of hand grenades and M79 rounds. Each defaults to 0.\r\n"
    "GrenadeBlastEnemies=0\r\n"
    "; 1 pauses player actions during the fall and get-up.\r\n"
    "GrenadeBlastPlayer=0\r\n"
    "; Exploding level objects such as gas cylinders and barrels.\r\n"
    "ObjectBlastEnemies=0\r\n"
    "ObjectBlastPlayer=0\r\n"
    "\r\n"
    "[Impulse]\r\n"
    "; 0 turns off extra pushes from weapons and explosions. The multipliers stay saved.\r\n"
    "Enabled=1\r\n"
    "; How hard weapons throw bodies. 0 is no push. All multiplies every weapon below,\r\n"
    "; and 5.0 is the most a weapon can reach that way.\r\n"
    "All=2.5\r\n"
    "LeadPipe=1.0\r\n"
    "BaseballBat=1.0\r\n"
    "Beretta=1.0\r\n"
    "DualBeretta=1.0\r\n"
    "DesertEagle=1.0\r\n"
    "SawedOff=1.0\r\n"
    "PumpShotgun=1.0\r\n"
    "Ingram=1.0\r\n"
    "DualIngram=1.0\r\n"
    "ColtCommando=1.0\r\n"
    "Jackhammer=1.0\r\n"
    "Molotov=1.0\r\n"
    "Grenade=1.0\r\n"
    "M79=1.0\r\n"
    "Sniper=1.0\r\n"
    "\r\n"
    "[Body]\r\n"
    "; How heavy bodies are. Above 1.0 bullets, explosions and the player move them less,\r\n"
    "; below 1.0 they fly further. From 0.2 to 5.0.\r\n"
    "Weight=1.0\r\n"
    "; How hard bodies fall. Above 1.0 they drop faster and fly lower, below 1.0 they float.\r\n"
    "; From 0.2 to 3.0.\r\n"
    "Gravity=1.0\r\n"
    "\r\n"
    "[Explosion]\r\n"
    "; Seconds the game's own blown-away animation plays before the ragdoll takes over.\r\n"
    "; 0 switches to the ragdoll at once, 3.0 is the maximum.\r\n"
    "AnimationTime=0.2\r\n"
    "\r\n"
    "[Molotov]\r\n"
    "; Seconds the game's burning animation plays before the ragdoll takes over.\r\n"
    "; 0 switches to the ragdoll at once, 6.0 is the maximum. A bullet or a grenade ends it sooner.\r\n"
    "AnimationTime=2.5\r\n"
    "\r\n"
    "[Wounds]\r\n"
    "; Show wounds and blood pools. Turning this off clears all marks.\r\n"
    "Enabled=1\r\n";

static wchar_t g_ini_path[MAX_PATH];
static float g_values[MENU_END - MENU_FIRST];
static int g_loaded;

static float clamped(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

/* Preserve the game's INI rules, including the original Log exception.
   The slider step is for user input only. Never round a custom multiplier. */
static float setting_value(int id, const MenuSettingInfo* setting, float value) {
    if (!setting->ticks)
        return (id == MENU_LOG ? value != 0 : value == 1) ? 1.f : 0.f;
    value = clamped(value, setting->low, setting->high);
    return id == MENU_WORKERS ? (float)(int)value : value;
}

/* Keep comments, spacing and unknown lines byte for byte. UTF-16LE has
   a BOM. For ANSI and UTF-8 widen bytes individually, never changing the
   code page. Leave room for one new heading and line. */
enum { kEditRoom = 96 };
static wchar_t* read_text(HANDLE source, int* wide) {
    DWORD high, bytes, size = GetFileSize(source, &high);
    if (size == INVALID_FILE_SIZE || high || size > INT_MAX / sizeof(wchar_t) - kEditRoom)
        return NULL;
    wchar_t* text = malloc((size + kEditRoom) * sizeof(wchar_t));
    if (!text || !ReadFile(source, text, size, &bytes, NULL) || bytes != size)
        goto invalid;
    *wide = size >= 2 && text[0] == 0xfeff;
    if (*wide) {
        if (size % 2)
            goto invalid;
        size /= 2;
    } else {
        for (DWORD i = size; i > 0; --i)
            text[i - 1] = ((unsigned char*)text)[i - 1];
    }
    text[size] = 0;
    if (wcslen(text) == size)
        return text;
invalid:
    free(text);
    return NULL;
}

static wchar_t* find_setting(wchar_t* text, const wchar_t* section, const wchar_t* key,
                             wchar_t** insert, wchar_t** after) {
    *insert = NULL;
    size_t ks = wcslen(key), ss = wcslen(section);
    for (wchar_t* p = text; *p;) {
        wchar_t* stop = p + wcscspn(p, L"\r\n");
        wchar_t* line = p + wcsspn(p, L" \t");
        p = stop + (*stop == L'\r');
        p += *p == L'\n';
        if (*line == L'[') {
            if (*insert)
                break;
            line++;
            line += wcsspn(line, L" \t");
            if (!_wcsnicmp(line, section, ss)) {
                line += ss;
                if (line[wcsspn(line, L" \t")] == L']')
                    *insert = p;
            }
        } else if (*insert && !_wcsnicmp(line, key, ks)) {
            wchar_t* first = line + ks;
            first += wcsspn(first, L" \t");
            if (*first != L'=')
                continue;
            first++;
            first += wcsspn(first, L" \t");
            wchar_t* last = first + wcscspn(first, L";#\r\n");
            while (last > first && (last[-1] == L' ' || last[-1] == L'\t'))
                --last;
            if (last - first >= 2 && (*first == L'"' || *first == L'\'') && last[-1] == *first) {
                ++first;
                --last;
            }
            *after = last;
            return first;
        }
    }
    return NULL;
}

/* GetPrivateProfileStringW skips the first heading of UTF-8 files with
   a BOM. Use the same value boundaries as the menu editor in that case. */
struct IniReader {
    const wchar_t* path;
    wchar_t* utf8;
};

static wchar_t* read_utf8(const wchar_t* path) {
    HANDLE source = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (source == INVALID_HANDLE_VALUE)
        return NULL;
    char bom[3];
    DWORD bytes;
    int wide;
    wchar_t* text = NULL;
    if (ReadFile(source, bom, 3, &bytes, NULL) && bytes == 3 && !memcmp(bom, "\xef\xbb\xbf", 3) &&
        SetFilePointer(source, 0, NULL, FILE_BEGIN) == 0)
        text = read_text(source, &wide);
    CloseHandle(source);
    return text;
}

/* A number from the file, usual when there is none. Accept a decimal comma. */
static float number(const struct IniReader* ini, const wchar_t* section, const wchar_t* key,
                    float usual) {
    wchar_t text[64];
    wchar_t *end, *start = text;
    wchar_t* comma;
    double value;
    if (ini->utf8) {
        wchar_t* insert;
        wchar_t* first = find_setting(ini->utf8 + 3, section, key, &insert, &end);
        if (!first || first == end)
            return usual;
        size_t count = end - first < 63 ? (size_t)(end - first) : 63;
        wmemcpy(text, first, count);
        text[count] = 0;
    } else if (!GetPrivateProfileStringW(section, key, L"", text, 64, ini->path))
        return usual;
    comma = wcschr(text, L',');
    if (comma)
        *comma = L'.';
    if (*start == L'"' || *start == L'\'')
        ++start;
    value = wcstod(start, &end);
    if (end == start || value != value)
        return usual;
    return value < -1.0e6 ? -1.0e6f : value > 1.0e6 ? 1.0e6f : (float)value;
}

void config_load(const wchar_t* path) {
    struct IniReader ini = { path, NULL };
    DWORD wrote;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    int i;
    DWORD length = GetFullPathNameW(path, MAX_PATH, g_ini_path, NULL);
    if (!length || length >= MAX_PATH)
        g_ini_path[0] = 0;
    if (file != INVALID_HANDLE_VALUE) {
        WriteFile(file, kDefaults, (DWORD)strlen(kDefaults), &wrote, NULL);
        CloseHandle(file);
    } else
        ini.utf8 = read_utf8(path);
    for (i = MENU_FIRST; i < MENU_VISIBLE_END; ++i) {
        const MenuSettingInfo* setting = menu_setting(i);
        float value = number(&ini, setting->section, setting->key, setting->usual);
        g_values[i - MENU_FIRST] = setting_value(i, setting, value);
    }
    /* Individual effects are internal. Only [Wounds] Enabled persists. */
    for (; i < MENU_END; ++i)
        g_values[i - MENU_FIRST] = 1.f;
    g_loaded = 1;
    free(ini.utf8);
}

/* The Windows profile writer can reformat unrelated lines. Change just
   the first matching value or insert one line after the section heading. */
static int edit_setting(wchar_t* text, const wchar_t* section, const wchar_t* key, const wchar_t* value) {
    wchar_t entry[kEditRoom], *insert, *last;
    wchar_t* end = text + wcslen(text);
    wchar_t* first = find_setting(text, section, key, &insert, &last);
    if (first) {
        size_t count = wcslen(value);
        wmemmove(first + count, last, end - last + 1);
        wmemcpy(first, value, count);
        return 1;
    }
    const wchar_t* eol = wcspbrk(text, L"\r\n");
    const wchar_t* newline = !eol || (*eol == L'\r' && eol[1] == L'\n') ? L"\r\n" :
        *eol == L'\r' ? L"\r" : L"\n";
    wchar_t* at = insert ? insert : end;
    int terminated = at == text || at[-1] == L'\n' || at[-1] == L'\r';
    const wchar_t* before = terminated ? L"" : newline;
    const wchar_t* after = terminated ? newline : L"";
    int count = insert
        ? swprintf_s(entry, kEditRoom, L"%ls%ls=%ls%ls", before, key, value, after)
        : swprintf_s(entry, kEditRoom, L"%ls[%ls]%ls%ls=%ls%ls", before, section, newline, key, value, after);
    if (count < 0)
        return 0;
    wmemmove(at + count, at, end - at + 1);
    wmemcpy(at, entry, count);
    return 1;
}

/* Finish writing a sibling before replacing the original in one rename.
   Keep the source locked against writers while preparing the replacement. */
static int save_setting(const wchar_t* section, const wchar_t* key, const wchar_t* value) {
    wchar_t temp[MAX_PATH], *text = NULL;
    const wchar_t* name = wcsrchr(g_ini_path, L'\\');
    HANDLE source, output;
    DWORD size, bytes;
    int wide, ok = 0;
    if (!name || _snwprintf_s(temp, MAX_PATH, _TRUNCATE, L"%.*ls~md-%08lx-%08lx.tmp",
            (int)(name + 1 - g_ini_path), g_ini_path, GetCurrentProcessId(), GetTickCount()) < 0)
        return 0;
    source = CreateFileW(g_ini_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (source == INVALID_HANDLE_VALUE)
        return 0;
    text = read_text(source, &wide);
    if (!text)
        goto done;
    int prefix = wide ? 1 : !wcsncmp(text, L"\xef\xbb\xbf", 3) ? 3 : 0;
    if (!edit_setting(text + prefix, section, key, value))
        goto done;
    size = (DWORD)wcslen(text);
    if (wide)
        size *= 2;
    else
        for (DWORD i = 0; i < size; ++i)
            ((unsigned char*)text)[i] = (unsigned char)text[i];
    output = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (output == INVALID_HANDLE_VALUE)
        goto done;
    ok = WriteFile(output, text, size, &bytes, NULL) && bytes == size && FlushFileBuffers(output);
    CloseHandle(output);
    CloseHandle(source);
    source = INVALID_HANDLE_VALUE;
    if (!ok || !MoveFileExW(temp, g_ini_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp);
        ok = 0;
    }
done:
    if (source != INVALID_HANDLE_VALUE)
        CloseHandle(source);
    free(text);
    return ok;
}

float config_menu_get(int id) {
    if (id < MENU_FIRST || id >= MENU_END)
        return 0;
    if (!g_loaded)
        return id < MENU_VISIBLE_END ? menu_setting(id)->usual : 1.f;
    return g_values[id - MENU_FIRST];
}

int config_menu_set(int id, float value) {
    const MenuSettingInfo* setting = menu_setting(id);
    wchar_t text[32];
    if (!g_loaded || !_finite(value))
        return 0;
    if (id >= MENU_VISIBLE_END && id < MENU_END) {
        g_values[id - MENU_FIRST] = value == 1.f ? 1.f : 0.f;
        return 1;
    }
    if (!setting)
        return 0;
    value = setting_value(id, setting, value);
    if (value == g_values[id - MENU_FIRST])
        return 1;
    /* Use the shortest precision that round-trips the chosen float. */
    for (int digits = 1; digits <= 9; ++digits) {
        swprintf_s(text, 32, L"%.*g", digits, (double)value);
        if (wcstof(text, NULL) == value)
            break;
    }
    if (!save_setting(setting->section, setting->key, text))
        return 0;
    g_values[id - MENU_FIRST] = value;
    return 1;
}

int config_menu_near(void) { return (int)config_menu_get(MENU_NEAR_ID); }
float config_menu_impulse(void) { return config_menu_get(MENU_IMPULSE_ID); }
int config_menu_set_near(int enabled) { return config_menu_set(MENU_NEAR_ID, enabled ? 1.f : 0.f); }
int config_menu_set_impulse(float value) { return config_menu_set(MENU_IMPULSE_ID, value); }

int config_log(void) { return (int)config_menu_get(MENU_LOG); }
int config_high_fps_fix(void) { return (int)config_menu_get(MENU_FPS); }
int config_workers(void) { return (int)config_menu_get(MENU_WORKERS); }

float config_jump_height(int shoot_dodge) {
    return config_menu_get(shoot_dodge ? MENU_DODGE_HEIGHT : MENU_JUMP);
}

int config_switch_available(int id) {
    if (id > MENU_WOUNDS_MASTER && id <= MENU_WOUNDS_MELEE_SOUND && !config_menu_get(MENU_WOUNDS_MASTER))
        return 0;
    if (id >= MENU_DISARM_BERETTA && id <= MENU_DISARM_SNIPER)
        return config_weapon_physics();
    switch (id) {
    case MENU_WOUNDS_BULLET_RANGE:
    case MENU_WOUNDS_CALIBER: return config_menu_get(MENU_WOUNDS_BULLETS) == 1;
    case MENU_WOUNDS_RANGE: return config_menu_get(MENU_WOUNDS_PELLETS) == 1;
    case MENU_WOUNDS_SOAK: return config_menu_get(MENU_WOUNDS_BULLETS) || config_menu_get(MENU_WOUNDS_PELLETS);
    case MENU_WOUNDS_STRONG_BURNS: return config_menu_get(MENU_WOUNDS_BURNS) == 1;
    case MENU_WOUNDS_CORPSE_BURNS: return config_menu_get(MENU_WOUNDS_BURNS) && config_menu_get(MENU_WOUNDS_CORPSES);
    case MENU_WOUNDS_MELEE_SOUND: return config_menu_get(MENU_WOUNDS_CORPSES) == 1;
    case MENU_WOUNDS_FRESH_BRUISES:
    case MENU_WOUNDS_PIPE:
    case MENU_WOUNDS_BAT: return config_menu_get(MENU_WOUNDS_BRUISES) == 1;
    case MENU_WOUNDS_BULLET_BLOOD: return config_menu_get(MENU_WOUNDS_TRAILS) && config_menu_get(MENU_WOUNDS_BULLETS);
    case MENU_WOUNDS_PELLET_BLOOD: return config_menu_get(MENU_WOUNDS_TRAILS) && config_menu_get(MENU_WOUNDS_PELLETS);
    case MENU_WOUNDS_BLAST_BLOOD: return config_menu_get(MENU_WOUNDS_TRAILS) && config_menu_get(MENU_WOUNDS_BLASTS);
    case MENU_WOUNDS_MELEE_BLOOD: return config_menu_get(MENU_WOUNDS_TRAILS) && config_menu_get(MENU_WOUNDS_BRUISES);
    case MENU_WOUNDS_HEAVY_BLEED:
    case MENU_WOUNDS_CORPSE_FLOW: return config_menu_get(MENU_WOUNDS_TRAILS) == 1;
    case MENU_ACTIVE:
        return config_shoot_dodge();
    case MENU_NEAR_ID:
    case MENU_FATAL:
    case MENU_BOSS_FALLS:
        return config_enemy_reactions();
    case MENU_BOSS_DISARM:
        return config_weapon_physics();
    case MENU_BOSS_BLAST:
        return config_any_blast(0);
    case MENU_HOLD:
        return config_enemy_reactions() && config_weapon_physics();
    case MENU_GRENADE_HIT:
        return config_knockdown();
    case MENU_KNOCK:
    case MENU_BLAST_ENEMIES:
    case MENU_BLAST_PLAYER:
    case MENU_OBJECT_ENEMIES:
    case MENU_OBJECT_PLAYER:
        return config_menu_get(MENU_KNOCK_MASTER) == 1;
    default:
        return 1;
    }
}

static int switch_on(int id) {
    return config_menu_get(id) == 1 && config_switch_available(id);
}

int config_wounds(int id) {
    return id >= MENU_WOUNDS_MASTER && id <= MENU_WOUNDS_MELEE_SOUND && switch_on(id);
}

int config_shoot_dodge(void) { return (int)config_menu_get(MENU_DODGE); }
int config_active_ragdoll(void) { return switch_on(MENU_ACTIVE); }
int config_prone_fire(void) { return (int)config_menu_get(MENU_PRONE); }

int config_knockdown(void) { return switch_on(MENU_KNOCK); }
int config_grenade_impact(void) { return switch_on(MENU_GRENADE_HIT); }

int config_grenade_blast(int player) {
    return switch_on(player ? MENU_BLAST_PLAYER : MENU_BLAST_ENEMIES);
}

int config_object_blast(int player) {
    return switch_on(player ? MENU_OBJECT_PLAYER : MENU_OBJECT_ENEMIES);
}

int config_any_blast(int player) {
    return config_grenade_blast(player) || config_object_blast(player);
}

float config_weight(void) { return config_menu_get(MENU_WEIGHT); }
float config_gravity(void) { return config_menu_get(MENU_GRAVITY); }
float config_blast_time(void) { return config_menu_get(MENU_EXPLOSION_TIME); }
float config_burn_time(void) { return config_menu_get(MENU_MOLOTOV_TIME); }

int config_weapon_physics(void) { return (int)config_menu_get(MENU_WEAPONS); }

int config_disarm_weapon(int weapon) {
    // WEAPONID 3..11 are the pistols, shotguns, Ingrams and Colt. Skip explosives.
    if (weapon == 15)
        return switch_on(MENU_DISARM_SNIPER);
    return weapon >= 3 && weapon <= 11 && switch_on(MENU_DISARM_BERETTA + weapon - 3);
}

int config_enemy_reactions(void) { return (int)config_menu_get(MENU_ENEMIES); }
int config_boss_falls(void) { return switch_on(MENU_BOSS_FALLS); }
int config_boss_blast(void) { return switch_on(MENU_BOSS_BLAST); }
int config_boss_disarm(void) { return switch_on(MENU_BOSS_DISARM); }
int config_near_miss_reactions(void) { return switch_on(MENU_NEAR_ID); }
int config_fatal_reactions(void) { return switch_on(MENU_FATAL); }
int config_hold_weapon_on_death(void) { return switch_on(MENU_HOLD); }

/* The fifteen per-weapon menu entries follow the game's weapon IDs. */
float config_push(int weapon) {
    if (!config_menu_get(MENU_IMPULSE_ENABLED))
        return 0.f;
    float force = config_menu_impulse();
    if (weapon > 0 && weapon <= MENU_SNIPER - MENU_IMPULSE_ID)
        force *= config_menu_get(MENU_IMPULSE_ID + weapon);
    return clamped(force, 0.f, 5.f);
}
