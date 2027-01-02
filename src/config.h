#ifndef MAXDYNAMICS_CONFIG_H
#define MAXDYNAMICS_CONFIG_H

#include <wchar.h>
#include "menu_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The player's settings, MaxDynamics.ini next to MaxDynamics.asi. */

/* Reads the file, writing it with the defaults first when it is not there.
   Anything missing or unreadable keeps its default. */
void config_load(const wchar_t* path);
/* Stored preferences survive a disabled parent. The menu and gameplay
   share the same conditions for dependent switches. */
float config_menu_get(int id);
int config_menu_set(int id, float value);
int config_switch_available(int id);
/* Only MENU_WOUNDS_MASTER is public. Per-effect overrides last until config_load. */
int config_wounds(int id);
int config_menu_near(void);
float config_menu_impulse(void);
int config_menu_set_near(int enabled);
int config_menu_set_impulse(float value);
/* Whether the log file is wanted. Off until a file turns it on. */
int config_log(void);
int config_weapon_physics(void);
/* The firing weapon's WEAPONID. Single and paired guns have separate switches. */
int config_disarm_weapon(int weapon);
/* Physical reactions to bullets for enemies, independent of Max's dive. */
int config_enemy_reactions(void);
int config_boss_falls(void);
int config_boss_blast(void);
int config_boss_disarm(void);
int config_near_miss_reactions(void);
int config_fatal_reactions(void);
int config_hold_weapon_on_death(void);
/* Keep the player's takeoff consistent at high frame rates. */
int config_high_fps_fix(void);
/* -1 selects up to two helpers, 0 stays on the game thread. */
int config_workers(void);
/* Height multiplier for ordinary jumps (0) or shoot dodges (1) at any FPS. */
float config_jump_height(int shoot_dodge);
/* Brace and rebound during the player's slow-motion shoot dodges. */
int config_shoot_dodge(void);
int config_active_ragdoll(void);
/* Keep firing after a shoot dodge, independently of collisions. */
int config_prone_fire(void);
/* MasterEnabled gates both contact and blast knockdowns.
   Enabled controls contact and direct grenade hits only. */
int config_knockdown(void);
int config_grenade_impact(void);
/* Independent switches for living enemies (0) and the player (1). */
int config_grenade_blast(int player);
int config_object_blast(int player);
int config_any_blast(int player);
/* Body push multiplier for a weapon (WEAPONID_*, 0 when unknown).
   Returns 0 to 5, or 0 when Impulse is off. The menu retains the stored values. */
float config_push(int weapon);
/* How heavy bodies are, 0.2 to 5: pushes are divided by it. */
float config_weight(void);
/* How many times as hard as usual bodies fall, 0.2 to 3. */
float config_gravity(void);
/* Seconds the game's blown-away animation plays before the bodies take over. */
float config_blast_time(void);
/* Seconds it plays for a man who burns to death. */
float config_burn_time(void);

#ifdef __cplusplus
}
#endif

#endif
