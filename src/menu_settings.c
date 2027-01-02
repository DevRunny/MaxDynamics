#include "menu_settings.h"
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SWITCH(section, key, initial, label, tip) { L##section, L##key, 0, 1, initial, 0, label, tip }
#define FORCE(key, label) { L"Impulse", L##key, 0, 5, 1, 51, label, "Multiplies All weapons (0 to 5). Default 1. Requires Impulse." }
#define DISARM(key, initial, label) SWITCH("DisarmWeapons", key, initial, label, "Allow shots from this weapon to disarm enemies. Requires Weapon physics.")

/* Keep the order of enum MenuSetting. Ticks only affect the UI. Loading
   an INI or visiting a page preserves intermediate hand-edited values. */
static const MenuSettingInfo settings[] = {
    SWITCH("EnemyReactions", "NearMissReactions", 1, "Near misses", "Flinch at close calls. Requires Hit reactions."),
    { L"Impulse", L"All", 0, 5, 2.5f, 51, "All weapons", "Overall hit force (0 to 5). Default 2.5. Requires Impulse." },
    FORCE("LeadPipe", "Lead pipe"),
    FORCE("BaseballBat", "Baseball bat"),
    FORCE("Beretta", "Beretta"),
    FORCE("DualBeretta", "Dual Berettas"),
    FORCE("DesertEagle", "Desert Eagle"),
    FORCE("SawedOff", "Sawed-off"),
    FORCE("PumpShotgun", "Pump shotgun"),
    FORCE("Ingram", "Ingram"),
    FORCE("DualIngram", "Dual Ingrams"),
    FORCE("ColtCommando", "Colt Commando"),
    FORCE("Jackhammer", "Jackhammer"),
    FORCE("Molotov", "Molotov"),
    FORCE("Grenade", "Grenade"),
    FORCE("M79", "M79"),
    FORCE("Sniper", "Sniper rifle"),
    SWITCH("Log", "Enabled", 0, "Logging", "Write diagnostics to MaxDynamics.log."),
    { L"PhysicsFixes", L"WorkerThreads", -1, 2, -1, 4, "Workers", "Physics helpers from left to right: Auto, 0, 1, 2." },
    SWITCH("PhysicsFixes", "HighFPSFix", 1, "High FPS fix", "Keep jumps consistent above 60 FPS."),
    { L"PhysicsFixes", L"JumpHeight", .25f, 2, 1, 36, "Jump height", "Regular jumps only (0.25 to 2). Default 1." },
    { L"PhysicsFixes", L"ShootDodgeHeight", .25f, 2, 2, 36, "Dive height", "Shoot dodge height (0.25 to 2). Default 2." },
    SWITCH("WeaponPhysics", "Enabled", 0, "Weapon physics", "Allow disarming, weapon pickups and melee attacks."),
    SWITCH("WeaponPhysics", "HoldWeaponOnDeath", 1, "Death grip", "Briefly hold a gun. Requires Weapon physics and Hit reactions."),
    SWITCH("EnemyReactions", "Enabled", 0, "Hit reactions", "Enemies stagger, cover wounds and regain balance."),
    SWITCH("EnemyReactions", "FatalReactions", 1, "Fatal hits", "Stagger after a fatal hit. Requires Hit reactions."),
    SWITCH("ShootDodge", "Enabled", 0, "Wall impacts", "Max braces against walls and furniture during a shoot dodge."),
    SWITCH("ShootDodge", "ActiveRagdoll", 0, "Active ragdoll", "Simulate Max's joints on impact. Requires Wall impacts."),
    SWITCH("ShootDodge", "ProneFire", 0, "Prone fire", "Keep firing from the ground after a shoot dodge."),
    SWITCH("Knockdown", "Enabled", 0, "Body contact", "Max can jump or roll into enemies. Requires Knockdowns."),
    SWITCH("Knockdown", "GrenadeImpact", 0, "Grenade hit", "Direct grenade hits before detonation. Requires Body contact."),
    SWITCH("Knockdown", "GrenadeBlastEnemies", 0, "Blasts vs foes", "Grenades and M79 can topple enemies. Requires Knockdowns."),
    SWITCH("Knockdown", "GrenadeBlastPlayer", 0, "Blasts vs Max", "Grenades and M79 can topple Max. Requires Knockdowns."),
    SWITCH("Knockdown", "ObjectBlastEnemies", 0, "Props vs foes", "Exploding objects can topple enemies. Requires Knockdowns."),
    SWITCH("Knockdown", "ObjectBlastPlayer", 0, "Props vs Max", "Exploding objects can topple Max. Requires Knockdowns."),
    { L"Body", L"Weight", .2f, 5, 1, 49, "Weight", "Heavier bodies move less when hit (0.2 to 5). Default 1." },
    { L"Body", L"Gravity", .2f, 3, 1, 29, "Gravity", "How fast bodies fall (0.2 to 3). Default 1." },
    { L"Explosion", L"AnimationTime", 0, 3, .2f, 61, "Blast time", "Delay before a physical fall (0 to 3 s, step 0.05). Default 0.2." },
    { L"Molotov", L"AnimationTime", 0, 6, 2.5f, 61, "Burn time", "Seconds of burning before a physical fall (0 to 6). Default 2.5." },
    SWITCH("Impulse", "Enabled", 1, "Impulse", "Turn hit force on or off. Keeps all weapon multipliers."),
    SWITCH("Knockdown", "MasterEnabled", 1, "Knockdowns", "Turn this page on or off. Keeps the individual settings."),
    SWITCH("Bosses", "BulletKnockdowns", 0, "Bullet knockdown", "Bullets can knock bosses down. Requires Hit reactions."),
    SWITCH("Bosses", "Disarm", 0, "Disarm", "Shoot weapons out of bosses' hands. Requires Weapon physics."),
    SWITCH("Bosses", "BlastKnockdowns", 1, "Blast knockdown", "Allow Blasts vs foes and Props vs foes to affect bosses."),
    DISARM("Beretta", 1, "Beretta"),
    DISARM("DualBeretta", 1, "Dual Berettas"),
    DISARM("DesertEagle", 1, "Desert Eagle"),
    DISARM("SawedOff", 0, "Sawed-off"),
    DISARM("PumpShotgun", 0, "Pump shotgun"),
    DISARM("Ingram", 0, "Ingram"),
    DISARM("DualIngram", 0, "Dual Ingrams"),
    DISARM("ColtCommando", 0, "Colt Commando"),
    DISARM("Jackhammer", 0, "Jackhammer"),
    DISARM("Sniper", 1, "Sniper rifle"),
    SWITCH("Wounds", "Enabled", 1, "Wounds",
           "Show wounds and blood pools. Turning this off clears all marks.")
};

typedef char CheckMenuCount[sizeof settings / sizeof *settings == MENU_VISIBLE_END - MENU_FIRST ? 1 : -1];

const MenuSettingInfo* menu_setting(int id) {
    return id >= MENU_FIRST && id < MENU_VISIBLE_END ? &settings[id - MENU_FIRST] : NULL;
}

int menu_slider_text(int id, float value, char* text, size_t capacity) {
    const MenuSettingInfo* s = menu_setting(id);
    char number[24] = "Auto";
    if (!text || !capacity) return 0;
    text[0] = 0;
    if (!s || !s->ticks || !_finite(value) || value < s->low || value > s->high)
        return 0;
    if (id == MENU_WORKERS && value != (int)value) return 0;
    if (id != MENU_WORKERS || value != -1) {
        /* Six significant digits cover every tick. Preserve extra precision
           from hand-edited INI values without displaying float noise. */
        for (int digits = 6; digits <= 9; ++digits) {
            if (sprintf_s(number, sizeof number, "%.*g", digits, value == 0 ? 0.0 : (double)value) < 0)
                return 0;
            if (strtof(number, NULL) == value) break;
        }
        char* comma = strchr(number, ',');
        if (comma) *comma = '.';
    }
    if (strlen(number) + 3 > capacity) return 0;
    return sprintf_s(text, capacity, "(%s)", number) > 0;
}
