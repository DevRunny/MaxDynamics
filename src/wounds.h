#ifndef MAXDYNAMICS_WOUNDS_H
#define MAXDYNAMICS_WOUNDS_H

#include "menu_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

// Special marks use these IDs only in the visual damage callbacks.
enum { WOUNDS_FIRE = -10, WOUNDS_BLAST = -11, WOUNDS_PIPE = -12, WOUNDS_BAT = -13, WOUNDS_FATAL_FIRE = -14 };

// Use the projectile type resolved at impact, even after a weapon switch.
static inline int wounds_hit_option(int weapon) {
    switch (weapon) {
    case WOUNDS_FIRE: case WOUNDS_FATAL_FIRE: return MENU_WOUNDS_BURNS;
    case WOUNDS_BLAST: return MENU_WOUNDS_BLASTS;
    case WOUNDS_PIPE: case WOUNDS_BAT: return MENU_WOUNDS_BRUISES;
    case 6: case 7: case 11: return MENU_WOUNDS_PELLETS;
    default: return MENU_WOUNDS_BULLETS;
    }
}

// Skip repeated fire ticks before traversing the whole skeleton.
int wounds_fire_cooling(void* actor, unsigned owner, void* top);

// Positions and directions use level space, as in game.h. Neither the worker
// nor the renderer needs to dereference a character after these callbacks.
// A negative range denotes an unavailable origin. Zero is point blank.
void wounds_hit(void* actor, unsigned owner, void* top, int part, const float point[3],
            const float dir[3], int weapon, float damage, int dead, int player, float rangeMeters);
// Recheck death at draw time. A lethal shot can arrive while health is positive.
void wounds_place(void* top, const float roomToLevel[12], const float placement[12], int player, int dead);
void wounds_frame(float dt);
void wounds_pool_frame(float dt);
void wounds_pool_scene(void);
// Retain model light samples across room groups belonging to the same view.
void wounds_shadow_view(void);
void wounds_shadow_pass(const float room_to_level[12]);
// Share the completed scene and depth buffer even if only shadows are enabled.
int wounds_floor_draw(const float room_to_level[12], int reticle, int blood, int shadows);
// Live feet are sampled in level space, independently of hits or visible models.
int wounds_steps_active(void);
int wounds_steps_near(void* actor, unsigned number, const float root[3]);
void wounds_foot_pose(void* actor, unsigned number, void* top, int left,
                     const float sole[3], const float facing[3], float height, int nativeStep);
// Drop only the disabled effect, including pending and in-flight work.
void wounds_disable(int id);
void wounds_clear(void);
void wounds_forget(void* actor);
void wounds_device(void* device);
void wounds_reset(void);
void wounds_present(void);

#ifdef __cplusplus
}
#endif
#endif
