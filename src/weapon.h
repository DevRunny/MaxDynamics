#ifndef MAXDYNAMICS_WEAPON_H
#define MAXDYNAMICS_WEAPON_H

#ifdef __cplusplus
extern "C" {
#endif

/* A slot is allocated only after a positive association with an enemy drop.
   There is no scan of level items by model, position or weapon type. */
enum { WEAPON_SLOTS = 48 };
int weapon_spawn(int slot, int id, const float pose[12], const float velocity[3], void* fallen_owner);
/* A scavenged gun can still be on an enemy's belt when physics is disabled. */
int weapon_return_carried(int slot, int id, const float pose[12], const float velocity[3]);
/* Only the death drop can request a grip, once, on its original hand.
   The same dynamic body supplies the pickup path before and after release. */
int weapon_grip(int slot, void* owner, int held, int side);
int weapon_gripped(int slot);
void weapon_release(int slot);
void weapon_release_grips(void);
void weapon_forget_owner(void* owner);
void weapon_grip_step(void);
void weapon_remove(int slot);
void weapon_retire(int slot);
int weapon_pose(int slot, float pose[12]);
int weapon_supported(int slot);
int weapon_grounded(int slot);
int weapon_accessible(int slot, const float feet[3]);
int weapon_strike(const float from[3], const float to[3], float impulse);
/* Entry distance along a unit ray, or a negative value on a miss. */
float weapon_held(int id, const float mount[12], const float from[3], const float dir[3], float range);
int weapon_hand(const float from[3], const float dir[3], const float right[3], const float left[3]);
/* Earliest reachable point along relative motion, or >1 if out of reach. */
float weapon_reach(int slot, int owner, const float before[3], const float now[3]);
int weapon_route(int slot, const float start[3], const float threat[3], int retreat, float step[3]);
/* Check the full roll at takeoff or just the next step. All points are feet. */
int weapon_roll_clear(int slot, const void* top, const float from[3], const float to[3], const float player[3], int full);
int weapon_melee_clear(const float chest[3], const float target[3]);
void weapon_start_frame(void);
void weapon_collect_level(void);
void weapon_sample_step(void);
void weapon_reset(void);

static inline int weapon_single(int id) {
    return id == 4 || id == 9 ? id - 1 : id;
}
static inline int weapon_pair(int id) {
    return id == 3 || id == 8 ? id + 1 : 0;
}

#ifdef __cplusplus
}
#endif
#endif
