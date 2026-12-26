#ifndef MAXDYNAMICS_POLICY_H
#define MAXDYNAMICS_POLICY_H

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
/* The game runs fire, melee swings and real explosions through one handler. */
enum { BLAST_NONE, BLAST_EXPLOSION, BLAST_FIRE, BLAST_MELEE, BLAST_OTHER };
/* The game is about to apply one, and has just applied it. `projectile` is what
   exploded; the weapon returned goes back in with `outer`, the damage radius. */
int policy_before_explosion(int kind, const void* projectile);
void policy_after_explosion(int kind, int weapon, const float center[3], float outer);

#endif
