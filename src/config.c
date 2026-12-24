#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <stdlib.h>
#include "config.h"

enum { kWeapons = 16 };
static const float kMost = 5.0f;

/* By the game's weapon numbers; 0 has no line of its own. */
static const wchar_t* const kName[kWeapons] = {
    NULL, L"LeadPipe", L"BaseballBat", L"Beretta", L"DualBeretta", L"DesertEagle", L"SawedOff",
    L"PumpShotgun", L"Ingram", L"DualIngram", L"ColtCommando", L"Jackhammer", L"Molotov", L"Grenade", L"M79",
    L"Sniper"
};

static const char kDefaults[] =
    "; MaxRagdolls settings. Restart the game to apply changes.\r\n"
    "\r\n"
    "[Log]\r\n"
    "; 1 writes MaxRagdolls.log to the game folder, 0 turns it off.\r\n"
    "Enabled=0\r\n"
    "\r\n"
    "[Display]\r\n"
    "; Frame rate limit of the mod, 0 is no limit. From 20 to 1000.\r\n"
    "MaxFPS=0\r\n"
    "\r\n"
    "[Impulse]\r\n"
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
    "AnimationTime=2.5\r\n";

static int g_log;
static float g_all = 2.5f;
static float g_push[kWeapons] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };

static float g_weight = 1.0f;
static float g_gravity = 1.0f;
static float g_blast_time = 0.2f;
static float g_burn_time = 2.5f;
static int g_max_fps;

static float clamped(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

static float bounded(float value) {
    return clamped(value, 0.0f, kMost);
}

/* A number from the file, `usual` when there is none. A comma serves as the
   decimal point too. */
static float number(const wchar_t* path, const wchar_t* section, const wchar_t* key, float usual) {
    wchar_t text[64];
    wchar_t* end;
    wchar_t* comma;
    double value;
    GetPrivateProfileStringW(section, key, L"", text, 64, path);
    comma = wcschr(text, L',');
    if (comma)
        *comma = L'.';
    value = wcstod(text, &end);
    if (end == text || value != value)
        return usual;
    return value < -1.0e6 ? -1.0e6f : value > 1.0e6 ? 1.0e6f : (float)value;
}

void config_load(const wchar_t* path) {
    DWORD wrote;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    int i;
    if (file != INVALID_HANDLE_VALUE) {
        WriteFile(file, kDefaults, (DWORD)strlen(kDefaults), &wrote, NULL);
        CloseHandle(file);
    }
    g_log = number(path, L"Log", L"Enabled", 0.0f) != 0.0f;
    g_max_fps = (int)number(path, L"Display", L"MaxFPS", 0.0f);
    if (g_max_fps <= 0)
        g_max_fps = 0;
    else
        g_max_fps = (int)clamped((float)g_max_fps, 20.0f, 1000.0f);
    g_all = bounded(number(path, L"Impulse", L"All", 2.5f));
    for (i = 1; i < kWeapons; i++)
        g_push[i] = bounded(number(path, L"Impulse", kName[i], 1.0f));
    g_weight = clamped(number(path, L"Body", L"Weight", 1.0f), 0.2f, 5.0f);
    g_gravity = clamped(number(path, L"Body", L"Gravity", 1.0f), 0.2f, 3.0f);
    g_blast_time = clamped(number(path, L"Explosion", L"AnimationTime", 0.2f), 0.0f, 3.0f);
    g_burn_time = clamped(number(path, L"Molotov", L"AnimationTime", 2.5f), 0.0f, 6.0f);
}

int config_max_fps(void) {
    return g_max_fps;
}

float config_weight(void) {
    return g_weight;
}

float config_gravity(void) {
    return g_gravity;
}

float config_blast_time(void) {
    return g_blast_time;
}

float config_burn_time(void) {
    return g_burn_time;
}

int config_log(void) {
    return g_log;
}

float config_push(int weapon) {
    if (weapon < 0 || weapon >= kWeapons)
        weapon = 0;
    return bounded(g_all * g_push[weapon]);
}
