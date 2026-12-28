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
    "; MaxDynamics settings. Restart the game to apply changes.\r\n"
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
    "[EnemyReactions]\r\n"
    "; 1 enables physical hit reactions, balance and wound guarding for enemies.\r\n"
    "Enabled=0\r\n"
    "; Flinch when bullets pass close to the head or shoulders or hit a nearby surface.\r\n"
    "NearMissReactions=1\r\n"
    "; A dying enemy may finish a step or brace against a wall.\r\n"
    "FatalReactions=1\r\n"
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
static int g_high_fps_fix = 1;
static int g_workers = -1;
static float g_jump_height = 1.0f;
static float g_shoot_dodge_height = 2.0f;
static int g_weapon_physics;
static int g_enemy_reactions;
static int g_near_misses, g_fatal_reactions, g_hold_weapon;
static int g_shoot_dodge;
static int g_active_ragdoll;
static int g_prone_fire;
static int g_knockdown;
static int g_grenade_impact;
static int g_blast_enemies, g_blast_player;
static int g_object_enemies, g_object_player;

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
    g_weapon_physics = number(path, L"WeaponPhysics", L"Enabled", 0.0f) == 1.0f;
    g_enemy_reactions = number(path, L"EnemyReactions", L"Enabled", 0.0f) == 1.0f;
    g_near_misses = g_enemy_reactions && number(path, L"EnemyReactions", L"NearMissReactions", 1) == 1;
    g_fatal_reactions = g_enemy_reactions && number(path, L"EnemyReactions", L"FatalReactions", 1) == 1;
    g_hold_weapon = g_enemy_reactions && g_weapon_physics && number(path, L"WeaponPhysics", L"HoldWeaponOnDeath", 1) == 1;
    g_shoot_dodge = number(path, L"ShootDodge", L"Enabled", 0.0f) == 1.0f;
    g_active_ragdoll = g_shoot_dodge && number(path, L"ShootDodge", L"ActiveRagdoll", 0.0f) == 1.0f;
    g_prone_fire = number(path, L"ShootDodge", L"ProneFire", 0.0f) == 1.0f;
    g_knockdown = number(path, L"Knockdown", L"Enabled", 0.0f) == 1.0f;
    g_grenade_impact = g_knockdown && number(path, L"Knockdown", L"GrenadeImpact", 0.0f) == 1.0f;
    g_blast_enemies = number(path, L"Knockdown", L"GrenadeBlastEnemies", 0.0f) == 1.0f;
    g_blast_player = number(path, L"Knockdown", L"GrenadeBlastPlayer", 0.0f) == 1.0f;
    g_object_enemies = number(path, L"Knockdown", L"ObjectBlastEnemies", 0.0f) == 1.0f;
    g_object_player = number(path, L"Knockdown", L"ObjectBlastPlayer", 0.0f) == 1.0f;
    g_high_fps_fix = number(path, L"PhysicsFixes", L"HighFPSFix", 1.0f) == 1.0f;
    g_workers = (int)clamped(number(path, L"PhysicsFixes", L"WorkerThreads", -1.0f), -1.0f, 2.0f);
    g_jump_height = clamped(number(path, L"PhysicsFixes", L"JumpHeight", 1.0f), 0.25f, 2.0f);
    g_shoot_dodge_height = clamped(number(path, L"PhysicsFixes", L"ShootDodgeHeight", 2.0f), 0.25f, 2.0f);
    g_all = bounded(number(path, L"Impulse", L"All", 2.5f));
    for (i = 1; i < kWeapons; i++)
        g_push[i] = bounded(number(path, L"Impulse", kName[i], 1.0f));
    g_weight = clamped(number(path, L"Body", L"Weight", 1.0f), 0.2f, 5.0f);
    g_gravity = clamped(number(path, L"Body", L"Gravity", 1.0f), 0.2f, 3.0f);
    g_blast_time = clamped(number(path, L"Explosion", L"AnimationTime", 0.2f), 0.0f, 3.0f);
    g_burn_time = clamped(number(path, L"Molotov", L"AnimationTime", 2.5f), 0.0f, 6.0f);
}

int config_high_fps_fix(void) {
    return g_high_fps_fix;
}

int config_workers(void) {
    return g_workers;
}

float config_jump_height(int shoot_dodge) {
    return shoot_dodge ? g_shoot_dodge_height : g_jump_height;
}

int config_shoot_dodge(void) {
    return g_shoot_dodge;
}

int config_active_ragdoll(void) {
    return g_active_ragdoll;
}

int config_prone_fire(void) {
    return g_prone_fire;
}

int config_knockdown(void) {
    return g_knockdown;
}

int config_grenade_impact(void) {
    return g_grenade_impact;
}

int config_grenade_blast(int player) {
    return player ? g_blast_player : g_blast_enemies;
}

int config_object_blast(int player) {
    return player ? g_object_player : g_object_enemies;
}

int config_any_blast(int player) {
    return config_grenade_blast(player) || config_object_blast(player);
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

int config_weapon_physics(void) {
    return g_weapon_physics;
}

int config_enemy_reactions(void) {
    return g_enemy_reactions;
}

int config_near_miss_reactions(void) { return g_near_misses; }
int config_fatal_reactions(void) { return g_fatal_reactions; }
int config_hold_weapon_on_death(void) { return g_hold_weapon; }

int config_log(void) {
    return g_log;
}

float config_push(int weapon) {
    if (weapon < 0 || weapon >= kWeapons)
        weapon = 0;
    return bounded(g_all * g_push[weapon]);
}
