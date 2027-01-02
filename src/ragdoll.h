#ifndef MAXDYNAMICS_RAGDOLL_H
#define MAXDYNAMICS_RAGDOLL_H

#include "bones.h"

#ifdef __cplusplus
extern "C" {
#endif

void ragdoll_drop_all(void);
/* Call on the game thread between updates after a worker or gravity change.
   A level that has not needed physics yet keeps its lazy initialization. */
void ragdoll_apply_settings(void);
int ragdoll_has(void* character);
/* Only a physical corpse can take over its death animation's landing cue. */
int ragdoll_owns_landing(void* character);
/* Reapply the last rendered corpse bones after the native animation tick.
   Returns zero until the first physical corpse draw, and on revival. */
int ragdoll_restore_corpse_pose(void* character);
/* Cheap render-pass hint. The contact query still validates ownership. */
int ragdoll_has_corpse_pose(void);
/* Match visible skinned meshes to physical corpses during scene rendering. */
int ragdoll_shadow_models(void** out, int capacity);
/* Bullet reactions use the level frame. A successful call consumes the
   impulse, including when the game reports death during this same shot. */
void ragdoll_observe(void* character);
/* Visual reactions do not enter the physical hit or firing paths. */
void ragdoll_near_flight(const float from[3], const float to[3], unsigned owner);
void ragdoll_near_hit(void* character);
void ragdoll_near_draw(void* top);
void ragdoll_near_restore(const void* top);
void ragdoll_near_stop(void);
void ragdoll_near_reset(void);
float ragdoll_near_state(void* actor, float* side);
int ragdoll_react(void* character, int part, const float* point, const float dir[3],
    float speed, float damage, int weapon);
int ragdoll_reacting(void* character);
int ragdoll_reaction_count(void);
/* -1 outside a live reaction or its brief fall, otherwise a barrel mask (R=1,
   L=2). Optional output adds a small level-space deflection to a unit ray. */
int ragdoll_reaction_aim(void* character, float direction[3]);
struct ReactionState {
    int contacts, steps, hand, wound, firing, dying;
    float reach, hand_gap, elapsed, support_slip;
    float leg_load[2], arm_loss[2]; /* effort shares and shoulder weakness, right then left */
    int fallback_steps;
};
int ragdoll_reaction_state(void* character, struct ReactionState* out);
/* Temporary physics for a living opponent. It does not mark a kill. */
int ragdoll_knock(void* character, const float direction[3], float speed, int low);
int ragdoll_blast_knock(void* character, const float center[3], float strength);
/* Contacts between a blast-thrown player and the standing models. Consume
   the strongest contact once, after Jolt has finished its simulation step. */
int ragdoll_player_thrown(void);
int ragdoll_player_contact(void* top, float direction[3], float* speed, int* low);
/* Camera target in level coordinates while the body controls the view.
   On normal recovery the lens can still use the landing mesh briefly. */
int ragdoll_camera_target(void* player, float target[3]);
int ragdoll_camera_landed(void* player);
void ragdoll_camera_done(void);
int ragdoll_camera_clear(void* player, const float eye[3], float to[3]);
int ragdoll_landing(void* player, const float controller[3]);
/* Finish the interrupted dodge's timed messages under the physical pose. */
int ragdoll_dodge_pending(void* player);
void ragdoll_dodge_progress(void* player, int clip);
int ragdoll_downed(void* character);
int ragdoll_riding(void* character);
/* Keep updating current falls and reactions after their triggers are off. */
int ragdoll_has_falls(void);
void ragdoll_release_down(void);
/* Observe the player's own recovery before any physics overrides. */
void ragdoll_rise_animation(void* player, int lower);
void ragdoll_record_rise(void* top);
/* Takes over a dead character. Bodies are built at once when the model has a
   known place, otherwise at its next draw. With `follow` the game's own death
   animation plays for that many seconds first, and the bodies take over its
   speed. */
int ragdoll_spawn(void* character, float follow);
/* The animation playing is the burning one: a bullet or an explosion ends it,
   which they do not do to any other. */
void ragdoll_burning(void* character);
/* How much of the animation's speed the bodies keep, 1 unless set. */
void ragdoll_carry(void* character, float share);
/* The renderer has just placed a model: write the physics pose into its bones. */
void ragdoll_place(void* top, const float placement[12]);
void ragdoll_advance(float seconds);
/* The renderer has just placed a man who is not a corpse: flying bodies bounce
   off him. `top` is his model, `feet` its place, the rest his bones. */
void ragdoll_man(void* top, const float feet[3], const float knees[3], const float pelvis[3], const float head[3]);
/* How many bodies there are, and how many of them are moving. */
int ragdoll_count(int* moving);
/* Matrix of a named bone of a corpse, posed as it is drawn: relative to `place`,
   or in level space when that is NULL. 0 when the character is not a corpse of
   ours, has not been drawn or has no such bone. */
int ragdoll_bone(void* character, const char* name, const float place[12], float m[12]);
/* Adds `velocity` in m/s to one part; the joints drag the rest along. Hits add
   up, but never drive the body as a whole faster than `limit` that way. */
void ragdoll_hit(void* character, int part, const float velocity[3], float limit);
/* Follow-up shots on the ground can move a single limb. Keep killing
   shots and the rest of their volley on the regular ragdoll_hit path. */
void ragdoll_corpse_hit(void* character, int part, const float velocity[3], float limit);
/* Does the path pass through this corpse as it lies now, within `margin` of a
   part? Gives the first such part and how far down the path it is, 0..1. */
int ragdoll_segment(void* character, const float from[3], const float to[3], float margin,
    int* part, float* along);
/* Endpoints on the actual support in level space, before any render bias.
   Gaps are measured from the capsule surface, in metres along the normal.
   The shoulder capsule is a second torso contact when present. */
struct RagdollShadowContact {
    void* character;
    float a[3], b[3], normal[3];
    float radius, gapA, gapB;
    int part;
    float cast; /* 0 contact only, -1 contact under a cast shadow, 1 cast */
};
int ragdoll_shadow_contacts(struct RagdollShadowContact* out, int capacity);
/* One static floor contact per grounded corpse in the displayed pose.
   id changes when the same character slot receives a new ragdoll.
   Query between steps, on the game thread, including for sleeping bodies. */
struct RagdollPoolContact {
    void *character, *top;
    float center[3], normal[3];
    unsigned id;
    int part; /* Do not join alternating torso and pelvis contacts. */
};
int ragdoll_pool_contacts(struct RagdollPoolContact* out, int capacity);
/* Cast down up to depth metres (0 < depth <= 3). If center is supplied,
   also reject points separated from that floor position by a wall. */
int ragdoll_pool_floor(void* character, const float from[3], float depth, const float center[3],
    float point[3], float normal[3]);
/* Vertical probe for a living actor over any nearby static level mesh.
   1 = floor, 0 = no cached hit, -1 = moving support, do not stamp. */
int ragdoll_step_floor(const float from[3], float depth, float point[3], float normal[3]);
/* Read-only area query on the displayed corpse pose. One contact per
   exposed body, in level space, including sleeping bodies. */
struct RagdollAreaContact {
    void *character, *top;
    int part;
    float point[3], distance;
};
int ragdoll_area_contacts(const float center[3], float radius, struct RagdollAreaContact* out, int capacity);
/* The pressure wave of an explosion: a corpse whose pelvis is within `inner`
   metres is thrown away from the centre at `peak` m/s, one further out slower,
   down to `rim` at `outer`; nearer than `from` and beyond `outer` nothing. Bodies
   behind a wall are left alone. A body already lying is tossed up instead, at
   `lift` times that speed; 0 sweeps it like the others. `bursting` marks a real
   explosion, which knocks a burning man out of his animation. */
void ragdoll_wave(const float center[3], float from, float inner, float outer, float peak, float rim, float lift,
    int bursting);
/* The man was moving at this speed when he died, and so does his body. */
void ragdoll_moving(void* character, const float velocity[3]);
/* Where the player's feet are this frame, or NULL: walking through the lying he
   brushes them aside, as the other men do. */
void ragdoll_player(const float feet[3]);

struct RagdollState {
    int built;
    int awake;
    float max_gap;    /* joint separation, metres */
    float min_flex;   /* knees and elbows, degrees; negative bends backwards */
    float max_flex;
    float max_speed;
    float vertical_speed; /* centre of mass, positive upwards, m/s */
    float over_limit; /* most a joint is past what a human body allows, degrees */
    int over_part;    /* the part hanging on that joint */
    float depth;      /* deepest one part of the body is inside another, m */
    int deep[2];
    float lowest;     /* lowest part centre above the floor */
    float bounds_min[3]; /* outside of the collision shapes in level coordinates */
    float cab_local[RAGDOLL_PARTS][3]; /* diagnostics for contact with the floor and step */
    float pelvis[3];
    float identity_mm;   /* error of the untouched pose at build time */
    float identity_deg;
    int support_hand, support_touch, protecting;
};
int ragdoll_state(void* character, struct RagdollState* out);

struct RagdollWorldState {
    const void* world;
    int workers;
    unsigned bodies, active;
    float gravity_y;
    float ahead; /* time between the displayed pose and the last physics step */
};
int ragdoll_world_state(struct RagdollWorldState* out);

#ifdef __cplusplus
}
#endif

#endif
