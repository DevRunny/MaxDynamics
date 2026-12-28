#ifndef MAXDYNAMICS_MENU_SETTINGS_H
#define MAXDYNAMICS_MENU_SETTINGS_H
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Stored IDs are independent of page order. Per-weapon IDs follow WEAPONID. */
enum MenuSetting {
    MENU_FIRST = 101,
    MENU_NEAR_ID = MENU_FIRST, MENU_IMPULSE_ID,
    MENU_LEAD_PIPE, MENU_BAT, MENU_BERETTA, MENU_DUAL_BERETTA,
    MENU_EAGLE, MENU_SAWED, MENU_PUMP, MENU_INGRAM, MENU_DUAL_INGRAM,
    MENU_COLT, MENU_JACKHAMMER, MENU_MOLOTOV, MENU_GRENADE, MENU_M79, MENU_SNIPER,
    MENU_LOG, MENU_WORKERS, MENU_FPS, MENU_JUMP, MENU_DODGE_HEIGHT,
    MENU_WEAPONS, MENU_HOLD, MENU_ENEMIES, MENU_FATAL,
    MENU_DODGE, MENU_ACTIVE, MENU_PRONE,
    MENU_KNOCK, MENU_GRENADE_HIT, MENU_BLAST_ENEMIES, MENU_BLAST_PLAYER,
    MENU_OBJECT_ENEMIES, MENU_OBJECT_PLAYER, MENU_WEIGHT, MENU_GRAVITY,
    MENU_EXPLOSION_TIME, MENU_MOLOTOV_TIME, MENU_IMPULSE_ENABLED, MENU_KNOCK_MASTER,
    MENU_BOSS_FALLS, MENU_BOSS_DISARM, MENU_BOSS_BLAST, MENU_END
};

typedef struct MenuSettingInfo {
    const wchar_t *section, *key;
    float low, high, usual;
    int ticks; /* Zero for a toggle. Sliders count both endpoints. */
    const char *label, *tip;
} MenuSettingInfo;

const MenuSettingInfo* menu_setting(int id);

#ifdef __cplusplus
}
#endif
#endif
