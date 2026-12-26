#ifndef MAXDYNAMICS_PORTAL_H
#define MAXDYNAMICS_PORTAL_H

#include <math.h>

/* Rooms of a level meet at flat convex openings whose normal looks into the
   room they belong to. Does the way from `from` to `to` leave through one?
   `along` is how far down the way, 0..1. The body may brush the frame. */
static int portal_crossed(const float normal[3], const float (*corner)[3], int corners, const float from[3],
    const float to[3], float* along) {
    const float slack = 0.05f;
    float before = 0.0f, after = 0.0f, at[3], t;
    int i, k, inner = 1, outer = 1;
    if (corners < 3)
        return 0;
    for (k = 0; k < 3; k++) {
        before += (from[k] - corner[0][k]) * normal[k];
        after += (to[k] - corner[0][k]) * normal[k];
    }
    if (!(before > -slack && after < 0.0f && before - after > 1.0e-5f))
        return 0;
    t = before > 0.0f ? before / (before - after) : 0.0f;
    for (k = 0; k < 3; k++)
        at[k] = from[k] + (to[k] - from[k]) * t;
    for (i = 0; i < corners; i++) {
        const float* a = corner[i];
        const float* b = corner[(i + 1) % corners];
        float e[3], p[3], side, length;
        for (k = 0; k < 3; k++) {
            e[k] = b[k] - a[k];
            p[k] = at[k] - a[k];
        }
        length = (float)sqrt((double)(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]));
        if (length < 1.0e-4f)
            continue;
        side = ((e[1] * p[2] - e[2] * p[1]) * normal[0] + (e[2] * p[0] - e[0] * p[2]) * normal[1]
            + (e[0] * p[1] - e[1] * p[0]) * normal[2]) / length;
        if (side < -slack)
            inner = 0;
        if (side > slack)
            outer = 0;
    }
    if (!inner && !outer)
        return 0;
    *along = t;
    return 1;
}

#endif
