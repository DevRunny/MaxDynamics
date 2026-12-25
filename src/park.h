#ifndef MAXRAGDOLLS_PARK_H
#define MAXRAGDOLLS_PARK_H

/* The mod moves a dead man to where his body lies. The game moves him too: a
   level that brings its enemies back takes the dead out of the way first, to a
   place of its own, and revives them there. Points are in the level's common
   coordinates. */

#include <math.h>

/* Too far for the engine to have nudged him: somebody has moved him. */
static __inline int park_far(const float a[3], const float b[3]) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z > 1.5f * 1.5f;
}

/* He is alive again and `now` still where the mod left him, so the game has not
   placed him anew. Standing up raises him: the height says little. */
static __inline int park_left_behind(const float now[3], const float left[3]) {
    float x = now[0] - left[0], z = now[2] - left[2];
    return x * x + z * z < 0.3f * 0.3f && fabsf(now[1] - left[1]) < 1.5f;
}

/* One step of a point going after `want` without a jerk, however that jumps:
   it speeds up and slows down smoothly and does not overshoot. `time` is about
   how far behind it stays, in seconds. */
static __inline void park_ease(float at[3], float speed[3], const float want[3], float time, float dt) {
    float rate = 2.0f / time, left = expf(-rate * dt);
    int i;
    for (i = 0; i < 3; i++) {
        float off = at[i] - want[i];
        float pull = (speed[i] + rate * off) * dt;
        speed[i] = (speed[i] - rate * pull) * left;
        at[i] = want[i] + (off + pull) * left;
    }
}

/* The native camera may still be aimed at the launch point even after
   the controller has been placed on the floor. Wait for the engine to
   catch up before easing away the remaining difference in framing. */
struct ParkLanding {
    float pivot[3];
    float elapsed, aligned;
};

static __inline float park_camera_follow(struct ParkLanding* state, float focus[3], float velocity[3],
    const float pivot[3], const float native[3], const float* falling, float dt) {
    float gap2 = 0.0f, x;
    int i;
    if (falling)
        state->elapsed = state->aligned = 0.0f;
    for (i = 0; i < 3; ++i) {
        float delta = native[i] - pivot[i];
        gap2 += delta * delta;
        /* Once control resumes, carry walking motion through immediately.
           Never apply the controller's move off the roof a second time. */
        if (!falling)
            focus[i] += pivot[i] - state->pivot[i];
        state->pivot[i] = pivot[i];
    }
    park_ease(focus, velocity, falling ? falling : pivot, 0.095f, dt);
    if (falling)
        return 1.0f;
    state->elapsed += dt;
    /* Allow for a tighter framing near a wall. A persistently distant
       camera must never pull the view back to the point of impact. */
    if (gap2 <= 0.45f * 0.45f || (state->elapsed > 0.20f && gap2 <= 1.0f))
        state->aligned += dt;
    else
        state->aligned = 0.0f;
    x = (state->aligned - 0.04f) / 0.24f;
    if (x <= 0.0f)
        return 1.0f;
    if (x >= 1.0f)
        return 0.0f;
    return (1.0f - x) * (1.0f - x) * (1.0f + 2.0f * x);
}

static __inline void park_blend_eye(const float eye[3], float to[3], float share) {
    int i;
    if (share < 1.0f)
        for (i = 0; i < 3; ++i)
            to[i] = eye[i] + share * (to[i] - eye[i]);
}

#endif
