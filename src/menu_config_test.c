#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"

static wchar_t path[MAX_PATH];

static int put(const void* content, DWORD size) {
    DWORD wrote;
    HANDLE out = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (out == INVALID_HANDLE_VALUE)
        return 0;
    int ok = WriteFile(out, content, size, &wrote, NULL) && wrote == size;
    CloseHandle(out);
    return ok;
}

static int matches(const void* content, DWORD size) {
    char copy[1024];
    DWORD read;
    HANDLE in = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (in == INVALID_HANDLE_VALUE)
        return 0;
    int ok = ReadFile(in, copy, sizeof copy, &read, NULL) && read == size && !memcmp(copy, content, size);
    CloseHandle(in);
    return ok;
}

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "menu config line %d: %s\n", __LINE__, #test); goto done; } } while (0)
#define PUT(s) CHECK(put((s), sizeof(s) - sizeof((s)[0])))
#define EXPECT(s) CHECK(matches((s), sizeof(s) - sizeof((s)[0])))

/* Expectations come from the public INI format, independently of the
   table driving the menu. Exercise every ID against an old sparse file. */
static const struct SettingCase {
    int id;
    const char *section, *key;
    float initial;
    const char* changed;
} cases[] = {
    { MENU_NEAR_ID, "EnemyReactions", "NearMissReactions", 1, "0" },
    { MENU_IMPULSE_ID, "Impulse", "All", 2.5f, "3.25" },
    { MENU_LEAD_PIPE, "Impulse", "LeadPipe", 1, "0.125" },
    { MENU_BAT, "Impulse", "BaseballBat", 1, "0.25" },
    { MENU_BERETTA, "Impulse", "Beretta", 1, "0.375" },
    { MENU_DUAL_BERETTA, "Impulse", "DualBeretta", 1, "0.5" },
    { MENU_EAGLE, "Impulse", "DesertEagle", 1, "0.625" },
    { MENU_SAWED, "Impulse", "SawedOff", 1, "0.75" },
    { MENU_PUMP, "Impulse", "PumpShotgun", 1, "0.875" },
    { MENU_INGRAM, "Impulse", "Ingram", 1, "0" },
    { MENU_DUAL_INGRAM, "Impulse", "DualIngram", 1, "1.125" },
    { MENU_COLT, "Impulse", "ColtCommando", 1, "1.25" },
    { MENU_JACKHAMMER, "Impulse", "Jackhammer", 1, "1.375" },
    { MENU_MOLOTOV, "Impulse", "Molotov", 1, "1.5" },
    { MENU_GRENADE, "Impulse", "Grenade", 1, "1.625" },
    { MENU_M79, "Impulse", "M79", 1, "1.75" },
    { MENU_SNIPER, "Impulse", "Sniper", 1, "1.875" },
    { MENU_LOG, "Log", "Enabled", 0, "1" },
    { MENU_WORKERS, "PhysicsFixes", "WorkerThreads", -1, "2" },
    { MENU_FPS, "PhysicsFixes", "HighFPSFix", 1, "0" },
    { MENU_JUMP, "PhysicsFixes", "JumpHeight", 1, "0.875" },
    { MENU_DODGE_HEIGHT, "PhysicsFixes", "ShootDodgeHeight", 2, "1.75" },
    { MENU_WEAPONS, "WeaponPhysics", "Enabled", 0, "1" },
    { MENU_HOLD, "WeaponPhysics", "HoldWeaponOnDeath", 1, "0" },
    { MENU_ENEMIES, "EnemyReactions", "Enabled", 0, "1" },
    { MENU_FATAL, "EnemyReactions", "FatalReactions", 1, "0" },
    { MENU_DODGE, "ShootDodge", "Enabled", 0, "1" },
    { MENU_ACTIVE, "ShootDodge", "ActiveRagdoll", 0, "1" },
    { MENU_PRONE, "ShootDodge", "ProneFire", 0, "1" },
    { MENU_KNOCK, "Knockdown", "Enabled", 0, "1" },
    { MENU_GRENADE_HIT, "Knockdown", "GrenadeImpact", 0, "1" },
    { MENU_BLAST_ENEMIES, "Knockdown", "GrenadeBlastEnemies", 0, "1" },
    { MENU_BLAST_PLAYER, "Knockdown", "GrenadeBlastPlayer", 0, "1" },
    { MENU_OBJECT_ENEMIES, "Knockdown", "ObjectBlastEnemies", 0, "1" },
    { MENU_OBJECT_PLAYER, "Knockdown", "ObjectBlastPlayer", 0, "1" },
    { MENU_WEIGHT, "Body", "Weight", 1, "2.125" },
    { MENU_GRAVITY, "Body", "Gravity", 1, "1.125" },
    { MENU_EXPLOSION_TIME, "Explosion", "AnimationTime", .2f, "0.875" },
    { MENU_MOLOTOV_TIME, "Molotov", "AnimationTime", 2.5f, "4.125" },
    { MENU_IMPULSE_ENABLED, "Impulse", "Enabled", 1, "0" },
    { MENU_KNOCK_MASTER, "Knockdown", "MasterEnabled", 1, "0" },
    { MENU_BOSS_FALLS, "Bosses", "BulletKnockdowns", 0, "1" },
    { MENU_BOSS_DISARM, "Bosses", "Disarm", 0, "1" },
    { MENU_BOSS_BLAST, "Bosses", "BlastKnockdowns", 1, "0" },
    { MENU_DISARM_BERETTA, "DisarmWeapons", "Beretta", 1, "0" },
    { MENU_DISARM_DUAL_BERETTA, "DisarmWeapons", "DualBeretta", 1, "0" },
    { MENU_DISARM_EAGLE, "DisarmWeapons", "DesertEagle", 1, "0" },
    { MENU_DISARM_SAWED, "DisarmWeapons", "SawedOff", 0, "1" },
    { MENU_DISARM_PUMP, "DisarmWeapons", "PumpShotgun", 0, "1" },
    { MENU_DISARM_INGRAM, "DisarmWeapons", "Ingram", 0, "1" },
    { MENU_DISARM_DUAL_INGRAM, "DisarmWeapons", "DualIngram", 0, "1" },
    { MENU_DISARM_COLT, "DisarmWeapons", "ColtCommando", 0, "1" },
    { MENU_DISARM_JACKHAMMER, "DisarmWeapons", "Jackhammer", 0, "1" },
    { MENU_DISARM_SNIPER, "DisarmWeapons", "Sniper", 1, "0" },
    { MENU_WOUNDS_MASTER, "Wounds", "Enabled", 1, "0" },
};

static int all_settings(void) {
    char expected[256];
    int id = MENU_FIRST;
    const char legacy[] = "; history\n[Other]\nEnabled=0\n";
    CHECK(sizeof cases / sizeof cases[0] == MENU_VISIBLE_END - MENU_FIRST);
    CHECK(DeleteFileW(path));
    config_load(path);
    CHECK(MENU_IMPULSE_ENABLED == 140 && GetPrivateProfileIntW(L"Impulse", L"Enabled", -1, path) == 1);
    CHECK(MENU_KNOCK_MASTER == 141 && GetPrivateProfileIntW(L"Knockdown", L"MasterEnabled", -1, path) == 1);
    CHECK(GetPrivateProfileIntW(L"Bosses", L"BulletKnockdowns", -1, path) == 0);
    CHECK(GetPrivateProfileIntW(L"Bosses", L"Disarm", -1, path) == 0);
    CHECK(GetPrivateProfileIntW(L"Bosses", L"BlastKnockdowns", -1, path) == 1);
    CHECK(MENU_WOUNDS_MASTER == 155 && MENU_WOUNDS_CORPSES == 164);
    CHECK(MENU_WOUNDS_ENEMIES == 165 && MENU_WOUNDS_CORPSE_FLOW == 174);
    CHECK(MENU_WOUNDS_BULLET_RANGE == 175 && MENU_WOUNDS_HEAVY_BLEED == 176 && MENU_WOUNDS_RICHER_BLOOD == 177);
    CHECK(MENU_WOUNDS_SOAK == 178 && MENU_WOUNDS_STRONG_BURNS == 179);
    CHECK(MENU_WOUNDS_CORPSE_BURNS == 180 && MENU_WOUNDS_FRESH_BRUISES == 181);
    CHECK(MENU_WOUNDS_MELEE_SOUND == 182);
    for (id = MENU_FIRST; id < MENU_VISIBLE_END; ++id) {
        const struct SettingCase* entry = &cases[id - MENU_FIRST];
        CHECK(id == entry->id && config_menu_get(id) == entry->initial);
        if (id >= MENU_DISARM_BERETTA && id <= MENU_DISARM_SNIPER)
            CHECK(GetPrivateProfileIntW(L"DisarmWeapons", menu_setting(id)->key, -1, path) == (UINT)entry->initial);
        if (id == MENU_WOUNDS_MASTER) {
            CHECK(GetPrivateProfileIntW(L"Wounds", L"Enabled", -1, path) == 1);
            wchar_t keys[64];
            CHECK(GetPrivateProfileStringW(L"Wounds", NULL, L"", keys, 64, path) == 8);
            CHECK(!wcscmp(keys, L"Enabled"));
            CHECK(config_wounds(id) && config_switch_available(id));
        }
    }
    for (id = MENU_FIRST; id < MENU_VISIBLE_END; ++id) {
        const struct SettingCase* entry = &cases[id - MENU_FIRST];
        float target = strtof(entry->changed, NULL);
        PUT(legacy);
        config_load(path);
        CHECK(config_menu_set(id, entry->initial));
        EXPECT(legacy);
        CHECK(config_menu_set(id, target) && config_menu_get(id) == target);
        int n = sprintf_s(expected, sizeof expected, "%s[%s]\n%s=%s\n",
                          legacy, entry->section, entry->key, entry->changed);
        CHECK(n > 0 && matches(expected, (DWORD)n));
        config_load(path);
        for (int j = MENU_FIRST; j < MENU_VISIBLE_END; ++j)
            CHECK(config_menu_get(j) == (j == id ? target : cases[j - MENU_FIRST].initial));
    }

    /* All keys in one file, including sections sharing the same key. */
    PUT(legacy);
    config_load(path);
    for (id = MENU_FIRST; id < MENU_VISIBLE_END; ++id)
        CHECK(config_menu_set(id, strtof(cases[id - MENU_FIRST].changed, NULL)));
    config_load(path);
    for (id = MENU_FIRST; id < MENU_VISIBLE_END; ++id)
        CHECK(config_menu_get(id) == strtof(cases[id - MENU_FIRST].changed, NULL));
    CHECK(config_log() && !config_high_fps_fix() && config_workers() == 2);
    CHECK(config_jump_height(0) == .875f && config_jump_height(1) == 1.75f);
    CHECK(config_weight() == 2.125f && config_gravity() == 1.125f);
    CHECK(config_blast_time() == .875f && config_burn_time() == 4.125f);
    CHECK(config_enemy_reactions() && config_weapon_physics() && !config_hold_weapon_on_death());
    CHECK(config_boss_falls() && config_boss_disarm());
    CHECK(!config_near_miss_reactions() && !config_fatal_reactions());
    CHECK(config_shoot_dodge() && config_active_ragdoll() && config_prone_fire());
    CHECK(!config_knockdown() && !config_grenade_impact());
    CHECK(!config_any_blast(0) && !config_any_blast(1));
    CHECK(config_menu_set(MENU_KNOCK_MASTER, 1));
    CHECK(config_knockdown() && config_grenade_impact());
    CHECK(!config_boss_blast());
    CHECK(config_grenade_blast(0) && config_grenade_blast(1) && config_object_blast(0) && config_object_blast(1));
    CHECK(config_menu_impulse() == 3.25f);
    for (int weapon = -1; weapon <= 16; ++weapon)
        CHECK(config_push(weapon) == 0.f);
    CHECK(config_menu_set(MENU_IMPULSE_ENABLED, 1));
    CHECK(config_push(-1) == 3.25f && config_push(16) == 3.25f && config_push(0) == 3.25f);
    CHECK(config_push(15) == 5.f);
    CHECK(config_menu_set_impulse(1.f));
    for (int weapon = 1; weapon <= 15; ++weapon)
        CHECK(config_push(weapon) == strtof(cases[weapon + 1].changed, NULL));
    return 1;
done:
    fprintf(stderr, "setting ID %d\n", id);
    return 0;
}

static int wound_settings(void) {
    PUT("[Other]\nEnabled=0\n");
    config_load(path);
    CHECK(!config_wounds(MENU_IMPULSE_ENABLED) && !config_wounds(MENU_END));
    for (int id = MENU_WOUNDS_MASTER; id < MENU_END; ++id)
        CHECK(config_wounds(id));
    EXPECT("[Other]\nEnabled=0\n");

    /* Only [Wounds] Enabled is public. Foreign keys and sections are
       ignored on load and survive both insertion and updates. */
#define EXTRA_KEYS "BulletWounds=0\nMeleeSound=0\n[Other]\nEnabled=0\n"
    PUT("[Wounds]\n" EXTRA_KEYS);
    config_load(path);
    CHECK(config_wounds(MENU_WOUNDS_MASTER) && config_wounds(MENU_WOUNDS_MELEE_SOUND));
    EXPECT("[Wounds]\n" EXTRA_KEYS);
    CHECK(config_menu_set(MENU_WOUNDS_MASTER, 0));
    EXPECT("[Wounds]\nEnabled=0\n" EXTRA_KEYS);
    config_load(path);
    for (int id = MENU_WOUNDS_MASTER; id < MENU_END; ++id)
        CHECK(!config_wounds(id));
    CHECK(config_menu_set(MENU_WOUNDS_MASTER, 1));
    EXPECT("[Wounds]\nEnabled=1\n" EXTRA_KEYS);
    config_load(path);
    for (int id = MENU_WOUNDS_MASTER; id < MENU_END; ++id)
        CHECK(config_wounds(id));
    for (int id = MENU_VISIBLE_END; id < MENU_END; ++id) {
        CHECK(!menu_setting(id));
        CHECK(config_menu_set(id, 0) && !config_menu_get(id));
    }
    EXPECT("[Wounds]\nEnabled=1\n" EXTRA_KEYS);
    config_load(path);
    for (int id = MENU_WOUNDS_MASTER; id < MENU_END; ++id)
        CHECK(config_wounds(id));
    PUT("\xef\xbb\xbf[Wounds]\n" EXTRA_KEYS);
    config_load(path);
    CHECK(config_wounds(MENU_WOUNDS_MASTER));
    CHECK(config_menu_set(MENU_WOUNDS_MASTER, 0));
    EXPECT("\xef\xbb\xbf[Wounds]\nEnabled=0\n" EXTRA_KEYS);
    config_load(path);
    CHECK(!config_wounds(MENU_WOUNDS_MASTER));
    CHECK(config_menu_set(MENU_WOUNDS_MASTER, 1));
    EXPECT("\xef\xbb\xbf[Wounds]\nEnabled=1\n" EXTRA_KEYS);
    config_load(path);
    CHECK(config_wounds(MENU_WOUNDS_MASTER) && config_wounds(MENU_WOUNDS_BULLETS));
#undef EXTRA_KEYS
    PUT("[Wounds]\nEnabled=invalid\n[Other]\nEnabled=0\n");
    config_load(path);
    CHECK(config_wounds(MENU_WOUNDS_MASTER));
    PUT("[Wounds]\nEnabled=0\n[Other]\nEnabled=1\n");
    config_load(path);
    CHECK(!config_wounds(MENU_WOUNDS_MASTER));
    CHECK(config_menu_set(MENU_WOUNDS_MASTER, 1));
    EXPECT("[Wounds]\nEnabled=1\n[Other]\nEnabled=1\n");

    /* Internal overrides still let the simulation tests isolate individual effects. */
    for (int mask = 0; mask < 16; ++mask) {
        int master = mask & 1, bruises = (mask >> 1) & 1;
        int trails = (mask >> 2) & 1, melee = (mask >> 3) & 1;
        CHECK(config_menu_set(MENU_WOUNDS_MASTER, (float)master));
        CHECK(config_menu_set(MENU_WOUNDS_BRUISES, (float)bruises));
        CHECK(config_menu_set(MENU_WOUNDS_TRAILS, (float)trails));
        CHECK(config_menu_set(MENU_WOUNDS_MELEE_BLOOD, (float)melee));
        CHECK(config_switch_available(MENU_WOUNDS_MASTER));
        CHECK(config_wounds(MENU_WOUNDS_MASTER) == master);
        CHECK(config_wounds(MENU_WOUNDS_BRUISES) == (master && bruises));
        CHECK(config_wounds(MENU_WOUNDS_TRAILS) == (master && trails));
        CHECK(config_switch_available(MENU_WOUNDS_MELEE_BLOOD) == (master && bruises && trails));
        CHECK(config_wounds(MENU_WOUNDS_MELEE_BLOOD) == (mask == 15));
        CHECK(config_menu_get(MENU_WOUNDS_MELEE_BLOOD) == melee);
        CHECK(config_wounds(MENU_WOUNDS_BULLETS) == master && config_wounds(MENU_WOUNDS_CORPSES) == master);
        CHECK(config_wounds(MENU_WOUNDS_PIPE) == (master && bruises));
        CHECK(config_wounds(MENU_WOUNDS_BAT) == (master && bruises));
        CHECK(config_wounds(MENU_WOUNDS_FRESH_BRUISES) == (master && bruises));
        CHECK(config_wounds(MENU_WOUNDS_MELEE_SOUND) == master);
        CHECK(config_wounds(MENU_WOUNDS_CORPSE_FLOW) == (master && trails));
        CHECK(config_wounds(MENU_WOUNDS_HEAVY_BLEED) == (master && trails));
        CHECK(config_wounds(MENU_WOUNDS_RICHER_BLOOD) == master);
        CHECK(config_wounds(MENU_WOUNDS_SOAK) == master && config_wounds(MENU_WOUNDS_STRONG_BURNS) == master);
    }
    CHECK(config_menu_set(MENU_WOUNDS_CORPSES, 0) && config_wounds(MENU_WOUNDS_CORPSE_FLOW));
    CHECK(config_wounds(MENU_WOUNDS_FRESH_BRUISES));
    CHECK(config_menu_set(MENU_WOUNDS_FRESH_BRUISES, 0));
    CHECK(!config_wounds(MENU_WOUNDS_FRESH_BRUISES));
    CHECK(config_wounds(MENU_WOUNDS_PIPE) && config_wounds(MENU_WOUNDS_BAT));
    CHECK(config_menu_set(MENU_WOUNDS_FRESH_BRUISES, 1));
    CHECK(config_menu_set(MENU_WOUNDS_CORPSES, 1));
    for (int mask = 0; mask < 16; ++mask) {
        int bullet = mask & 1, shotgun = (mask >> 1) & 1;
        int blast = (mask >> 2) & 1, trails = (mask >> 3) & 1;
        CHECK(config_menu_set(MENU_WOUNDS_BULLETS, (float)bullet));
        CHECK(config_menu_set(MENU_WOUNDS_PELLETS, (float)shotgun));
        CHECK(config_menu_set(MENU_WOUNDS_BLASTS, (float)blast));
        CHECK(config_menu_set(MENU_WOUNDS_TRAILS, (float)trails));
        CHECK(config_wounds(MENU_WOUNDS_CALIBER) == bullet);
        CHECK(config_wounds(MENU_WOUNDS_BULLET_RANGE) == bullet);
        CHECK(config_wounds(MENU_WOUNDS_RANGE) == shotgun);
        CHECK(config_wounds(MENU_WOUNDS_SOAK) == (bullet || shotgun));
        CHECK(config_wounds(MENU_WOUNDS_BULLET_BLOOD) == (bullet && trails));
        CHECK(config_wounds(MENU_WOUNDS_PELLET_BLOOD) == (shotgun && trails));
        CHECK(config_wounds(MENU_WOUNDS_BLAST_BLOOD) == (blast && trails));
        CHECK(config_wounds(MENU_WOUNDS_MELEE_BLOOD) == trails);
        CHECK(config_wounds(MENU_WOUNDS_CORPSE_FLOW) == trails && config_wounds(MENU_WOUNDS_CORPSES));
    }
    CHECK(config_menu_set(MENU_WOUNDS_CALIBER, 0) && config_menu_set(MENU_WOUNDS_RANGE, 0));
    CHECK(config_wounds(MENU_WOUNDS_BULLET_RANGE));
    CHECK(config_menu_set(MENU_WOUNDS_BULLET_RANGE, 0) && config_menu_set(MENU_WOUNDS_RANGE, 1));
    CHECK(!config_wounds(MENU_WOUNDS_BULLET_RANGE) && config_wounds(MENU_WOUNDS_RANGE));
    CHECK(config_menu_set(MENU_WOUNDS_HEAVY_BLEED, 0) && config_menu_set(MENU_WOUNDS_RICHER_BLOOD, 0));
    CHECK(!config_wounds(MENU_WOUNDS_HEAVY_BLEED) && !config_wounds(MENU_WOUNDS_RICHER_BLOOD));
    CHECK(config_wounds(MENU_WOUNDS_TRAILS) && config_wounds(MENU_WOUNDS_BULLET_BLOOD));
    CHECK(config_menu_set(MENU_WOUNDS_BURNS, 0) && !config_wounds(MENU_WOUNDS_STRONG_BURNS));
    CHECK(config_menu_get(MENU_WOUNDS_STRONG_BURNS) && config_wounds(MENU_WOUNDS_SOAK));
    CHECK(config_menu_set(MENU_WOUNDS_BURNS, 1) && config_wounds(MENU_WOUNDS_STRONG_BURNS));
    for (int mask = 0; mask < 16; ++mask) {
        CHECK(config_menu_set(MENU_WOUNDS_MASTER, (float)(mask & 1)));
        CHECK(config_menu_set(MENU_WOUNDS_BURNS, (float)((mask >> 1) & 1)));
        CHECK(config_menu_set(MENU_WOUNDS_CORPSES, (float)((mask >> 2) & 1)));
        CHECK(config_menu_set(MENU_WOUNDS_CORPSE_BURNS, (float)((mask >> 3) & 1)));
        CHECK(config_switch_available(MENU_WOUNDS_CORPSE_BURNS) == ((mask & 7) == 7));
        CHECK(config_wounds(MENU_WOUNDS_CORPSE_BURNS) == (mask == 15));
        CHECK(config_menu_get(MENU_WOUNDS_CORPSE_BURNS) == (mask >> 3));
        CHECK(config_wounds(MENU_WOUNDS_BURNS) == ((mask & 3) == 3));
        CHECK(config_wounds(MENU_WOUNDS_CORPSES) == ((mask & 5) == 5));
        CHECK(config_switch_available(MENU_WOUNDS_MELEE_SOUND) == ((mask & 5) == 5));
        CHECK(config_wounds(MENU_WOUNDS_MELEE_SOUND) == ((mask & 5) == 5));
    }
    CHECK(config_menu_set(MENU_WOUNDS_MELEE_SOUND, 0));
    CHECK(!config_wounds(MENU_WOUNDS_MELEE_SOUND) && config_wounds(MENU_WOUNDS_CORPSES));
    CHECK(config_wounds(MENU_WOUNDS_PIPE) && config_wounds(MENU_WOUNDS_BAT));
    CHECK(config_menu_set(MENU_WOUNDS_PIPE, 0) && config_menu_set(MENU_WOUNDS_BAT, 0));
    CHECK(config_menu_set(MENU_WOUNDS_MELEE_SOUND, 1) && config_wounds(MENU_WOUNDS_MELEE_SOUND));
    return 1;
done:
    return 0;
}

static int impulse_settings(void) {
    /* Earlier INIs have no switch. Keep hand-tuned values and comments intact. */
#define TUNING "All=2,75  ; custom\nBeretta=0.125\nGrenade=0\nSniper=1.5\n[Other]\nEnabled=0"
    PUT("[Impulse]\n" TUNING);
    config_load(path);
    CHECK(config_menu_get(MENU_IMPULSE_ENABLED) == 1 && config_push(3) == .34375f);
    CHECK(config_menu_set(MENU_IMPULSE_ENABLED, 1));
    EXPECT("[Impulse]\n" TUNING);
    CHECK(config_menu_set(MENU_IMPULSE_ENABLED, 0) && config_push(3) == 0);
    EXPECT("[Impulse]\nEnabled=0\n" TUNING);
    config_load(path);
    CHECK(!config_push(0) && !config_push(3) && !config_push(15));
    CHECK(config_menu_impulse() == 2.75f && config_menu_get(MENU_BERETTA) == .125f);
    CHECK(config_menu_set(MENU_IMPULSE_ENABLED, 1));
    EXPECT("[Impulse]\nEnabled=1\n" TUNING);
    CHECK(config_push(0) == 2.75f && config_push(3) == .34375f && !config_push(13) && config_push(15) == 4.125f);
#undef TUNING
    CHECK(config_menu_set(MENU_IMPULSE_ENABLED, 0));
    CHECK(config_menu_set_impulse(1.25f) && config_menu_set(MENU_GRENADE, 2));
    CHECK(config_menu_impulse() == 1.25f && !config_push(13));
    CHECK(config_menu_set(MENU_IMPULSE_ENABLED, 1) && config_push(13) == 2.5f);
    CHECK(config_menu_set_impulse(0) && config_menu_get(MENU_IMPULSE_ENABLED) && !config_push(13));
    return 1;
done:
    return 0;
}

static int disarm_settings(void) {
    /* A 1.9.0 INI has the same weapon names in Impulse but no DisarmWeapons. */
    const char original[] = "[WeaponPhysics]\nEnabled=1\n[Impulse]\nBeretta=0\nDualBeretta=0.5\n"
                            "PumpShotgun=1\nSniper=0\n";
    static const int weapons[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 15};
    PUT(original);
    config_load(path);
    for (int w = -1; w <= 16; ++w)
        CHECK(config_disarm_weapon(w) == (w == 3 || w == 4 || w == 5 || w == 15));
    EXPECT(original);

    /* Select one gun at a time, including single and paired variants. */
    for (int id = MENU_DISARM_BERETTA; id <= MENU_DISARM_SNIPER; ++id)
        CHECK(config_menu_set(id, 0));
    for (int w = -1; w <= 16; ++w)
        CHECK(!config_disarm_weapon(w));
    CHECK(config_menu_set(MENU_IMPULSE_ENABLED, 0));
    for (int id = MENU_DISARM_BERETTA; id <= MENU_DISARM_SNIPER; ++id) {
        int selected = weapons[id - MENU_DISARM_BERETTA];
        CHECK(config_menu_set(id, 1) && config_disarm_weapon(selected));
        config_load(path);
        for (int w = -1; w <= 16; ++w)
            CHECK(config_disarm_weapon(w) == (w == selected));
        CHECK(config_menu_set(id, 0));
    }
    CHECK(config_menu_set(MENU_IMPULSE_ENABLED, 1));
    CHECK(!config_push(3) && config_push(4) == 1.25f && config_push(7) == 2.5f && !config_push(15));
    return 1;
done:
    return 0;
}

static int dependencies(void) {
    PUT("[EnemyReactions]\nEnabled=0\nNearMissReactions=1\nFatalReactions=1\n"
        "[WeaponPhysics]\nEnabled=0\nHoldWeaponOnDeath=1\n"
        "[ShootDodge]\nEnabled=0\nActiveRagdoll=1\nProneFire=1\n"
        "[Knockdown]\nEnabled=0\nGrenadeImpact=1\nGrenadeBlastEnemies=1\nObjectBlastPlayer=1\n");
    config_load(path);
    CHECK(!config_enemy_reactions() && !config_weapon_physics());
    CHECK(!config_near_miss_reactions() && !config_fatal_reactions() && !config_hold_weapon_on_death());
    CHECK(config_menu_get(MENU_NEAR_ID) == 1 && config_menu_get(MENU_FATAL) == 1 && config_menu_get(MENU_HOLD) == 1);
    CHECK(config_menu_set(MENU_WEAPONS, 1) && !config_hold_weapon_on_death());
    CHECK(config_menu_set(MENU_ENEMIES, 1));
    CHECK(config_near_miss_reactions() && config_fatal_reactions() && config_hold_weapon_on_death());
    CHECK(config_menu_set(MENU_FATAL, 0) && !config_fatal_reactions() && config_hold_weapon_on_death());
    CHECK(config_menu_set(MENU_WEAPONS, 0) && !config_hold_weapon_on_death() && config_near_miss_reactions());
    CHECK(config_menu_set(MENU_ENEMIES, 0) && config_menu_set(MENU_NEAR_ID, 0));
    CHECK(config_menu_set(MENU_ENEMIES, 1) && config_menu_set(MENU_WEAPONS, 1));
    CHECK(!config_near_miss_reactions() && !config_fatal_reactions() && config_hold_weapon_on_death());

    CHECK(!config_shoot_dodge() && !config_active_ragdoll() && config_prone_fire());
    CHECK(config_menu_get(MENU_ACTIVE) == 1 && config_menu_set(MENU_DODGE, 1) && config_active_ragdoll());
    CHECK(config_menu_set(MENU_DODGE, 0) && !config_active_ragdoll() && config_prone_fire());
    CHECK(!config_knockdown() && !config_grenade_impact() && config_menu_get(MENU_GRENADE_HIT) == 1);
    CHECK(config_grenade_blast(0) && !config_grenade_blast(1) && !config_object_blast(0) && config_object_blast(1));
    CHECK(config_menu_set(MENU_KNOCK, 1) && config_grenade_impact());
    CHECK(config_menu_set(MENU_KNOCK_MASTER, 0));
    CHECK(!config_knockdown() && !config_grenade_impact() && !config_any_blast(0) && !config_any_blast(1));
    CHECK(config_enemy_reactions() && config_hold_weapon_on_death() && config_push(3) == 2.5f);
    config_load(path);
    CHECK(!config_knockdown() && !config_grenade_impact() && !config_any_blast(0) && !config_any_blast(1));
    CHECK(config_menu_get(MENU_KNOCK) && config_menu_get(MENU_GRENADE_HIT));
    CHECK(config_menu_get(MENU_BLAST_ENEMIES) && config_menu_get(MENU_OBJECT_PLAYER));
    CHECK(config_menu_set(MENU_KNOCK_MASTER, 1) && config_knockdown() && config_grenade_impact());
    CHECK(config_grenade_blast(0) && !config_grenade_blast(1) && !config_object_blast(0) && config_object_blast(1));
    CHECK(config_menu_set(MENU_KNOCK, 0) && !config_grenade_impact());
    CHECK(config_menu_set(MENU_BLAST_ENEMIES, 0) && !config_any_blast(0) && config_any_blast(1));
    config_load(path);
    CHECK(config_hold_weapon_on_death() && !config_fatal_reactions() && !config_near_miss_reactions());
    CHECK(!config_active_ragdoll() && config_menu_get(MENU_ACTIVE) == 1 && config_prone_fire());
    CHECK(!config_grenade_impact() && config_menu_get(MENU_GRENADE_HIT) == 1);
    CHECK(!config_any_blast(0) && config_any_blast(1));

    /* Before MasterEnabled existed, Enabled=0 allowed any of the four blast switches. */
    PUT("[Knockdown]\nEnabled=0\nGrenadeImpact=1\nGrenadeBlastEnemies=1\nGrenadeBlastPlayer=1\n"
        "ObjectBlastEnemies=1\nObjectBlastPlayer=1\n");
    config_load(path);
    CHECK(config_menu_get(MENU_KNOCK_MASTER) && !config_knockdown() && !config_grenade_impact());
    CHECK(config_grenade_blast(0) && config_grenade_blast(1) && config_object_blast(0) && config_object_blast(1));
    return 1;
done:
    return 0;
}

static int boss_settings(void) {
    /* A player who enabled all combat options before the Bosses page
       existed retains the original boss protections. */
    const char original[] = "[EnemyReactions]\nEnabled=1\n[WeaponPhysics]\nEnabled=1\n"
                            "[Knockdown]\nEnabled=1\nGrenadeBlastEnemies=1\n";
    PUT(original);
    config_load(path);
    CHECK(!config_boss_falls() && !config_boss_disarm() && config_boss_blast());
    EXPECT(original);
    for (int mask = 0; mask < 8; ++mask) {
        CHECK(config_menu_set(MENU_BOSS_FALLS, (float)(mask & 1)));
        CHECK(config_menu_set(MENU_BOSS_DISARM, (float)((mask >> 1) & 1)));
        CHECK(config_menu_set(MENU_BOSS_BLAST, (float)(mask >> 2)));
        for (int parents = 0; parents < 4; ++parents) {
            CHECK(config_menu_set(MENU_ENEMIES, (float)(parents & 1)));
            CHECK(config_menu_set(MENU_WEAPONS, (float)(parents >> 1)));
            config_load(path);
            CHECK(config_boss_falls() == (mask & parents & 1));
            CHECK(config_boss_disarm() == ((mask & parents) >> 1));
            CHECK(config_boss_blast() == (mask >> 2));
            CHECK(config_menu_get(MENU_BOSS_FALLS) == (mask & 1));
            CHECK(config_menu_get(MENU_BOSS_DISARM) == ((mask >> 1) & 1));
            CHECK(config_knockdown());
        }
    }
    return 1;
done:
    return 0;
}

static int limits(void) {
    const char custom[] =
        "[Log]\nEnabled=2\n[PhysicsFixes]\nHighFPSFix=2\nWorkerThreads=1.8\nJumpHeight=0,9137\nShootDodgeHeight=11\n"
        "[Body]\nGravity=-2\nWeight=15\n[Explosion]\nAnimationTime=12\n[Molotov]\nAnimationTime=12\n";
    PUT(custom);
    config_load(path);
    CHECK(config_log() && !config_high_fps_fix() && config_workers() == 1);
    CHECK(config_jump_height(0) == .9137f && config_jump_height(1) == 2);
    CHECK(config_gravity() == .2f && config_weight() == 5 && config_blast_time() == 3 && config_burn_time() == 6);
    CHECK(!config_menu_set(MENU_FIRST - 1, 0) && !config_menu_set(MENU_END, 0));
    CHECK(config_menu_get(MENU_FIRST - 1) == 0 && config_menu_get(MENU_END) == 0);
    CHECK(!config_menu_set(MENU_WEIGHT, strtof("nan", NULL)) && !config_menu_set(MENU_LOG, strtof("inf", NULL)));
    CHECK(config_menu_set(MENU_JUMP, .9137f));
    EXPECT(custom);
    CHECK(config_menu_set(MENU_WORKERS, -4) && config_workers() == -1);
    CHECK(config_menu_set(MENU_WORKERS, 0) && config_workers() == 0);
    CHECK(config_menu_set(MENU_WORKERS, 8) && config_workers() == 2);
    CHECK(config_menu_set(MENU_DODGE_HEIGHT, -1) && config_jump_height(1) == .25f);
    CHECK(config_menu_set(MENU_GRAVITY, 4) && config_gravity() == 3);
    CHECK(config_menu_set(MENU_WEIGHT, -1) && config_weight() == .2f);
    CHECK(config_menu_set(MENU_EXPLOSION_TIME, -1) && config_blast_time() == 0 && config_burn_time() == 6);
    CHECK(config_menu_set(MENU_MOLOTOV_TIME, .543219f) && config_burn_time() == .543219f);
    config_load(path);
    CHECK(config_workers() == 2 && config_jump_height(0) == .9137f && config_jump_height(1) == .25f);
    CHECK(config_gravity() == 3 && config_weight() == .2f && config_blast_time() == 0 && config_burn_time() == .543219f);
    return 1;
done:
    return 0;
}

int main(void) {
    wchar_t build[MAX_PATH];
    DWORD length = GetFullPathNameW(L"build", MAX_PATH, build, NULL);
    int result = 1;
    HANDLE lock = INVALID_HANDLE_VALUE;
    if (!length || length >= MAX_PATH || !GetTempFileNameW(build, L"mcf", 0, path))
        return 1;
    CHECK(all_settings());
    CHECK(wound_settings());
    CHECK(impulse_settings());
    CHECK(disarm_settings());
    CHECK(dependencies());
    CHECK(boss_settings());
    CHECK(limits());

    /* A legacy config has only the parent. Never materialize defaults on read. */
    PUT("[EnemyReactions]\nEnabled=0\n; keyboard\n[Other]\nAll=20");
    config_load(path);
    CHECK(config_menu_near() && !config_near_miss_reactions());
    CHECK(config_menu_impulse() == 2.5f);
    CHECK(config_menu_set_near(1) && config_menu_set_impulse(2.5f));
    EXPECT("[EnemyReactions]\nEnabled=0\n; keyboard\n[Other]\nAll=20");
    CHECK(config_menu_set_near(0));
    EXPECT("[EnemyReactions]\nNearMissReactions=0\nEnabled=0\n; keyboard\n[Other]\nAll=20");
    config_load(path);
    CHECK(!config_menu_near() && !config_near_miss_reactions());
    CHECK(config_menu_set_near(1) && config_menu_near() && !config_near_miss_reactions());
    CHECK(config_menu_set_impulse(1.75f));
    EXPECT("[EnemyReactions]\nNearMissReactions=1\nEnabled=0\n; keyboard\n[Other]\nAll=20\n[Impulse]\nAll=1.75");

    /* Preserve indentation, mixed endings, custom keys and comments byte for byte. */
#define HEAD "; Мои настройки\r\n[enemyreactions]\nEnabled=1\r\n;NearMissReactions=0\r\n nEaRmIsSrEaCtIoNs = "
#define REST "\t; on\r\n[Other]\nNearMissReactions=1\n[IMPULSE]\r\nBeretta=0.5\r\nAllExtra=4\r\n\tAll =\t"
    PUT(HEAD "1" REST "2,75  ; x");
    config_load(path);
    CHECK(config_menu_near() && config_near_miss_reactions());
    CHECK(config_menu_impulse() == 2.75f && config_push(3) == 1.375f);
    CHECK(config_menu_set_near(0) && !config_menu_near() && !config_near_miss_reactions());
    EXPECT(HEAD "0" REST "2,75  ; x");
    CHECK(config_menu_set_impulse(4.5f) && config_push(3) == 2.25f);
    EXPECT(HEAD "0" REST "4.5  ; x");
    config_load(path);
    CHECK(!config_near_miss_reactions() && config_menu_impulse() == 4.5f);
    CHECK(config_menu_set_near(1) && config_near_miss_reactions());
    CHECK(config_menu_set_impulse(8) && config_menu_impulse() == 5);
    CHECK(config_menu_set_impulse(-1) && config_menu_impulse() == 0);
    EXPECT(HEAD "1" REST "0  ; x");

    PUT(L"\xfeff[Impulse]\r\nAll=\"2.5\"\r\n; проверка\r\n[EnemyReactions]");
    config_load(path);
    CHECK(config_menu_set_impulse(.1f) && config_menu_set_near(0));
    EXPECT(L"\xfeff[Impulse]\r\nAll=\"0.1\"\r\n; проверка\r\n[EnemyReactions]\r\nNearMissReactions=0");
    config_load(path);
    CHECK(config_menu_impulse() == .1f && !config_menu_near());

    PUT("\xef\xbb\xbf[Impulse]\nAll=2.5\n");
    config_load(path);
    CHECK(config_menu_set_impulse(3.125f));
    EXPECT("\xef\xbb\xbf[Impulse]\nAll=3.125\n");
    config_load(path);
    CHECK(config_menu_impulse() == 3.125f);
    PUT("\xef\xbb\xbf[EnemyReactions]\nEnabled=1\nNearMissReactions=0\n");
    config_load(path);
    CHECK(config_enemy_reactions() && !config_menu_near());
    CHECK(config_menu_set_near(1) && config_near_miss_reactions());
    EXPECT("\xef\xbb\xbf[EnemyReactions]\nEnabled=1\nNearMissReactions=1\n");
    PUT("[Impulse]\r\n; All=3\r\nAll=\t\"1.5\" ; old value\r\n");
    config_load(path);
    CHECK(config_menu_impulse() == 1.5f && config_menu_set_impulse(2));
    EXPECT("[Impulse]\r\n; All=3\r\nAll=\t\"2\" ; old value\r\n");
    config_load(path);
    CHECK(config_menu_impulse() == 2);
    PUT("[Impulse]\nAll=2\n[Custom]\nx=edited elsewhere\n");
    CHECK(config_menu_set_impulse(1.25f));
    EXPECT("[Impulse]\nAll=1.25\n[Custom]\nx=edited elsewhere\n");

    /* Reject a failed rename, leaving the last good live value intact. */
    lock = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(lock != INVALID_HANDLE_VALUE);
    CHECK(config_menu_set_impulse(1.25f));
    CHECK(!config_menu_set_impulse(3) && config_menu_impulse() == 1.25f);
    CHECK(!config_menu_set(MENU_IMPULSE_ENABLED, 0) && config_push(0) == 1.25f);
    CHECK(!config_menu_set_near(0) && config_menu_near());
    CHECK(!config_menu_set(MENU_ENEMIES, 1) && !config_enemy_reactions() && !config_near_miss_reactions());
    CHECK(!config_menu_set(MENU_WORKERS, 0) && config_workers() == -1);
    CHECK(!config_menu_set(MENU_GRAVITY, 1.5f) && config_gravity() == 1.f);
    CloseHandle(lock);
    lock = INVALID_HANDLE_VALUE;
    EXPECT("[Impulse]\nAll=1.25\n[Custom]\nx=edited elsewhere\n");
    CHECK(config_menu_set_near(0));
    EXPECT("[Impulse]\nAll=1.25\n[Custom]\nx=edited elsewhere\n[EnemyReactions]\nNearMissReactions=0\n");
    PUT("[Impulse]\nAll=1.25\0bad");
    CHECK(!config_menu_set_impulse(2) && config_menu_impulse() == 1.25f);
    EXPECT("[Impulse]\nAll=1.25\0bad");
    result = 0;
done:
    if (lock != INVALID_HANDLE_VALUE)
        CloseHandle(lock);
    if (!DeleteFileW(path))
        return 1;
    if (!result)
        puts("Menu configuration tests passed.");
    return result;
}
