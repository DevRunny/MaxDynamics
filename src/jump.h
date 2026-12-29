#ifndef MAXDYNAMICS_JUMP_H
#define MAXDYNAMICS_JUMP_H

#include <math.h>

/* characteranimid.h repeats these moves for wounded and two-handed sets.
   Rolls and get-ups are separate even when they play in slow motion. */
enum JumpKind { JumpNone, JumpNormal, JumpShootDodge };

static __inline enum JumpKind jump_kind(int lower) {
    if (lower < 0 || lower >= 280)
        return JumpNone;
    lower %= 70;
    if (lower >= 26 && lower <= 33)
        return JumpShootDodge;
    if (lower >= 38 && lower <= 41)
        return JumpNormal;
    return JumpNone;
}

/* Height is proportional to the square of launch speed. Scale only the
   upward impulse that C_Jump added, keeping any existing motion. */
static __inline float jump_velocity(float before, float after, float height) {
    float impulse = after - before;
    if (height == 1.0f || !(impulse > 0.0f && impulse <= 10.0f))
        return after;
    return before + impulse * sqrtf(height);
}

/* Character movement may split a frame at an animation message. Use the
   whole frame to detect high FPS and the actual slice to integrate motion.
   All distances are in metres, all times except 'real' are game seconds. */
typedef struct JumpRise {
    float advance;
    float remaining;
} JumpRise;

/* Give the collision sweep a full 60 Hz takeoff step. Keep the height
   gained by the equivalent launch slice, then pay back the rest. */
static __inline float jump_takeoff(JumpRise* rise, float frame, float real, float dt,
                                   float speed, float gravity, float dy) {
    const float reference = 1.0f / 60.0f;
    float step, extra, slice, freeTravel;
    rise->advance = rise->remaining = 0.0f;
    if (!(real > 0.0f && real < reference && frame > 0.0f && frame <= real * 1.001f &&
          dt > 0.0f && dt <= frame * 1.001f && speed > 0.0f && speed <= 11.0f &&
          gravity >= -60.0f && gravity <= 0.5f && dy > 0.0f))
        return dy;
    step = reference * (frame / real);
    extra = step * (speed + 0.5f * gravity * step) - dy;
    /* A 7.5 m/s jump at double height covers up to 0.177 m at 60 Hz. */
    if (!(extra > 0.0f && extra <= 0.18f))
        return dy;
    /* A slope cancels part of the game's 20 m/s² gravity during takeoff.
       Subtract the change in the subsequent free-flight height (v²/40)
       from the extra launch travel. Slight upward contact accelerations
       count as flat ground and never add a second impulse. */
    slice = dt * (reference / real);
    freeTravel = (slice - dt) * (speed + 0.5f * gravity * (slice + dt))
               * fminf(1.0f, fmaxf(0.0f, 1.0f + gravity / 20.0f));
    if (extra > freeTravel) {
        rise->advance = extra - freeTravel;
        rise->remaining = 0.06f;
    }
    return dy + extra;
}

/* Never pull the player down or reapply an impulse after a collision. */
static __inline float jump_continue(JumpRise* rise, float dt, float dy) {
    float part;
    if (!(rise->remaining > 0.0f && dt > 0.0f && dy > 0.0f)) {
        rise->advance = rise->remaining = 0.0f;
        return dy;
    }
    part = dt < rise->remaining ? rise->advance * (dt / rise->remaining) : rise->advance;
    if (part > dy * 0.5f)
        part = dy * 0.5f;
    rise->advance -= part;
    rise->remaining -= dt;
    return dy - part;
}

#endif
