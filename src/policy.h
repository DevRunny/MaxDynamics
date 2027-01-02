#ifndef MAXDYNAMICS_POLICY_H
#define MAXDYNAMICS_POLICY_H

/* Observe accepted hits on the player and NPCs before health changes.
   A capsule-only contact on a corpse has no CharacterHit damage value (0).
   Origin and point are in level space, each NULL when unavailable.
   WOUNDS_FIRE and WOUNDS_BLAST identify area damage. The game bridge resolves
   the active explosion centre and the nearest bone on the current rig. */
typedef void (*PolicyWoundFn)(void* actor, int part, const float point[3], const float dir[3],
                              int weapon, float damage, int dead, const float origin[3]);
void policy_set_wound_handler(PolicyWoundFn callback);
/* One flesh cue per pipe or bat contact with an already dead character.
   The native decal may play a surface sound even on a direct hit. */
typedef void (*PolicySwingSoundFn)(void* actor, int part, int kind);
void policy_set_swing_sound(PolicySwingSoundFn callback);
/* The old projectile pool is gone, including its shot origins and hit list. */
void policy_clear_flights(void);
/* Reusing a projectile is a new launch even at the previous endpoint. */
void policy_projectile_init(const void* projectile);
/* A confirmed pipe or bat contact may also generate a delayed melee wave.
   The projectile can be reused for a different swing at the same address. */
void policy_forget_swing(const void* projectile);
void policy_wound_swing(void* victim, void* attacker, int dead, float damage, int type,
    const char* bone, const void* projectile, int kind, const float at[3], const float way[3]);
/* A geometric corpse contact has no CharacterHit. Reuse the same per-swing
   duplicate guard as the native callback. */
void policy_swing_contact(void* victim, const void* projectile, int kind, int part,
                          const float point[3], const float way[3]);

/* The character is about to die; he still stands as he was drawn last. */
void policy_on_death(void* character);
void policy_frame(float dt);
/* A bullet is about to hurt a character, dead or with `health` left. `bone` is
   the name of the struck bone, empty when the game does not say. Returns 1
   for a new bullet hit eligible for enemy reactions, even when a missing
   pose prevents physical takeover. The game still applies the damage. */
int policy_on_bullet(void* character, void* shooter, int dead, float health, float damage, int type,
    const char* bone);
/* The game is about to move one of its projectiles from `from`, and has moved
   it to `to`. `from` is NULL when the place could not be read. `other` is the
   weapon of a shooter who is not the player, 0 when unknown; `way` is the unit
   vector the projectile is going, NULL when unknown. */
void policy_flight_begin(void* projectile, const float from[3], int by_player, int other, const float way[3]);
void policy_flight_end(const float from[3], const float to[3]);
/* Returns nonzero for a capsule crossing, so the tip fallback can be skipped. */
int policy_flight_end_swing(const float from[3], const float to[3], int kind);
/* The game runs fire, melee swings and real explosions through one handler. */
enum { BLAST_NONE, BLAST_EXPLOSION, BLAST_FIRE, BLAST_MELEE, BLAST_OTHER };
/* The game is about to apply one, and has just applied it. `projectile` is what
   exploded; the weapon returned goes back in with `outer`, the damage radius. */
int policy_before_explosion(int kind, const void* projectile);
void policy_after_explosion(int kind, int weapon, const float center[3], float outer);

#endif
