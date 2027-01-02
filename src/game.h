#ifndef MAXDYNAMICS_GAME_H
#define MAXDYNAMICS_GAME_H

#include "bones.h"

/* Everything the physics needs to know about the engine. A matrix is twelve
   floats: the X, Y and Z axes, then the translation. world = parent * local. */

#define RAG_MAX_NODES 128
/* Keep the street in reach when a character goes over a roof or fire escape. */
#define RAG_LANDING_DROP 64.0f

/* All positions are in one system for the whole level, whatever room a thing
   is in. */

struct GameSkeleton {
    void* top;                  /* model root the renderer places each draw */
    void* node[RAG_MAX_NODES];  /* skeleton subtree, parents first; [0] is the skeleton */
    int parent[RAG_MAX_NODES];  /* index into node[], -1 for [0] */
    int count;
    int part[RAGDOLL_PARTS];    /* index into node[], -1 when missing */
    int neck;                   /* optional helper bones, -1 when missing */
    int toe[2];                 /* right, left */
};

void game_boot(void);
void game_graphics(const char* backend);
void game_log(const char* fmt, ...);
int game_wounds_ready(void);
int game_casts_shadow(const void* actor);
/* Unit direction of light travel at the displayed torso, in level space. */
int game_shadow_ray(void* top, const float center[3], float ray[3]);
/* First body impact on the real floor. Called between simulation updates. */
void game_corpse_landed(void* character, const float at[3], const float normal[3]);
void game_wounds_before_output(const void* object);
/* Level-space transform at impact or during the current model draw. */
int game_wounds_bone(void* actor, int part, float out[12]);

int game_skeleton(void* character, struct GameSkeleton* out);
int game_is_dead(const void* character);
/* Named campaign opponents, excluding the player even with a custom skin. */
int game_boss(void* character);
/* The same engine objects, and the character is still dead. */
int game_skeleton_alive(void* character, const struct GameSkeleton* skel);
int game_skeleton_matches(void* character, const struct GameSkeleton* skel);
/* Where the renderer last put this model. 0 when it has not been drawn yet. */
int game_placement(const void* top, float out[12]);
/* Model placement from a live controller when a door obscures the actor. */
int game_door_placement(const void* actor, float out[12]);
void game_node_name(const void* node, char* out, int cap);
void game_read_local(const void* node, float m[12]);
void game_write_local(void* node, const float m[12]);
/* Places the model root; `m` is in the level's common coordinates. */
void game_write_top(void* node, const float m[12]);
/* Makes the engine rebuild world matrices for the node and everything below. */
void game_invalidate(void* node);
/* The world matrix as the engine computes it. Used to check our own math. */
int game_engine_world(void* node, float m[12]);
/* Draw-space transform before the camera room is mapped to the level. */
int game_model_world(void* node, float m[12]);
/* Last world matrix actually cached by the renderer. Do not recalculate it. */
int game_cached_world(void* node, float m[12]);
/* Static triangles near a point, nine floats each, in level coordinates.
   Only meaningful once a model has been drawn. Returns the triangle count.
   `body` holds points of the character's upper body, three floats each: small
   things that touch them are what he wears or holds, and never obstacles. */
int game_level_triangles(void* character, const float* body, int points, const float center[3], float reach,
    float* out, int max_triangles);
/* Bounded neighbourhood of the head, excluding the moving door panels. */
int game_cover_triangles(const float center[3], float reach, float* out, int capacity);
int game_shot_owner(void* actor, unsigned owner);
/* Moves a dead character to where his body is, from room to room: the game
   draws only those who stand in a room that is in sight. `ground` is the height
   of the floor under him. */
void game_follow(void* character, const float at[3], float ground);
/* Regular knockdowns cross rooms only on a verified lower landing. */
int game_knock_shift(void* character, const float from[3], const float to[3]);
int game_door_shift(void* character, const float from[3], const float to[3]);
void game_fall_damage(void* character, float fraction);
/* Living auto-aim target with a valid controller in the current level. */
int game_knock_target(void* character, float at[3], float* radius);
int game_reactions_ready(void);
/* Some level scripts pass the exploding object along with the damage. */
int game_blast_center(const void* source, float at[3]);
/* Spray at the contact (or the reported bone if hit is NULL). Only add a
   decal when the engine did not handle CharacterHit itself. */
void game_corpse_blood(void* projectile, void* character, int part, const float hit[3], const float dir[3], int decal);

void* game_player(void);
/* WEAPONID_* of the weapon a character holds, 0 when unknown. */
int game_weapon_id(const void* character);
int game_aim_ray(float eye[3], float dir[3]);
/* Level position of a named bone of a drawn character. */
int game_bone_point(void* character, const char* name, float out[3]);

#endif
