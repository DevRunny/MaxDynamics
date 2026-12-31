#ifndef MAXDYNAMICS_KNOCKDOWN_H
#define MAXDYNAMICS_KNOCKDOWN_H

#ifdef __cplusplus
extern "C" {
#endif

void knock_reset(void);
void knock_apply_settings(void);
void knock_animation(void* player, int lower);
int knock_tracking(void);
void knock_candidate(void* character, const float at[3], float radius);
/* Confirmed direct contact, independent of the player's current move. */
void knock_grenade(void* character, int part, const float direction[3], float strength);
void knock_blast(void* character, const float center[3], float strength, const void* wait_for, int weapon_blast);
void knock_blast_finish(const void* grenade);
void knock_frame(void* player, const float at[3], float seconds);
/* Incoming motion for this frame's contact with the door opener. */
int knock_door_velocity(void* player, void* opener, float velocity[3]);
void knock_door_hit(void* opener);
void knock_draw(void* top, const float placement[12]);

#ifdef __cplusplus
}
#endif
#endif
