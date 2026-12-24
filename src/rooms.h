#ifndef MAXRAGDOLLS_ROOMS_H
#define MAXRAGDOLLS_ROOMS_H

/* Every room of a level has coordinates of its own; an exit holds the matrix
   that takes a point of its room into the coordinates of the next one. The
   bodies need one system for the whole level, so each room gets the matrix
   from its own coordinates into that common one.

   A matrix is twelve floats: the X, Y and Z axes, then the translation. */

#include <math.h>
#include <string.h>

struct RoomLink {
    int from, to;
    float m[12]; /* coordinates of `from` into coordinates of `to` */
};

static __inline void rooms_identity(float m[12]) {
    memset(m, 0, 12 * sizeof(float));
    m[0] = m[4] = m[8] = 1.0f;
}

static __inline void rooms_point(const float m[12], const float p[3], float out[3]) {
    float r[3];
    int k;
    for (k = 0; k < 3; k++)
        r[k] = m[k] * p[0] + m[3 + k] * p[1] + m[6 + k] * p[2] + m[9 + k];
    memcpy(out, r, sizeof r);
}

static __inline void rooms_direction(const float m[12], const float d[3], float out[3]) {
    float r[3];
    int k;
    for (k = 0; k < 3; k++)
        r[k] = m[k] * d[0] + m[3 + k] * d[1] + m[6 + k] * d[2];
    memcpy(out, r, sizeof r);
}

/* b first, then a: what a child at `b` of a parent at `a` gets. */
static __inline void rooms_compose(const float a[12], const float b[12], float out[12]) {
    float r[12];
    int i;
    for (i = 0; i < 3; i++)
        rooms_direction(a, b + i * 3, r + i * 3);
    rooms_point(a, b + 9, r + 9);
    memcpy(out, r, sizeof r);
}

static __inline int rooms_invert(const float m[12], float out[12]) {
    float r[12], back[3], det;
    r[0] = m[4] * m[8] - m[5] * m[7];
    r[1] = m[2] * m[7] - m[1] * m[8];
    r[2] = m[1] * m[5] - m[2] * m[4];
    r[3] = m[5] * m[6] - m[3] * m[8];
    r[4] = m[0] * m[8] - m[2] * m[6];
    r[5] = m[2] * m[3] - m[0] * m[5];
    r[6] = m[3] * m[7] - m[4] * m[6];
    r[7] = m[1] * m[6] - m[0] * m[7];
    r[8] = m[0] * m[4] - m[1] * m[3];
    det = m[0] * r[0] + m[3] * r[1] + m[6] * r[2];
    if (!(fabsf(det) > 1.0e-6f)) {
        rooms_identity(out);
        return 0;
    }
    {
        int i;
        for (i = 0; i < 9; i++)
            r[i] /= det;
    }
    r[9] = r[10] = r[11] = 0.0f;
    rooms_direction(r, m + 9, back);
    r[9] = -back[0];
    r[10] = -back[1];
    r[11] = -back[2];
    memcpy(out, r, sizeof r);
    return 1;
}

/* Fills `frame` for `count` rooms, walking the links from room `first`. Rooms
   no link reaches start a system of their own. `known` is scratch space of
   `count` bytes. Returns how many links disagree with the result: rooms that
   can be reached two ways which do not meet. */
static __inline int rooms_solve(int count, const struct RoomLink* link, int links, int first,
    float (*frame)[12], unsigned char* known) {
    int i, k, next = 0, bad = 0;
    memset(known, 0, (size_t)count);
    if (first < 0 || first >= count)
        first = 0;
    while (first < count) {
        int grown = 1;
        rooms_identity(frame[first]);
        known[first] = 1;
        while (grown) {
            grown = 0;
            for (i = 0; i < links; i++) {
                float back[12];
                if (!known[link[i].from] || known[link[i].to] || !rooms_invert(link[i].m, back))
                    continue;
                rooms_compose(frame[link[i].from], back, frame[link[i].to]);
                known[link[i].to] = 1;
                grown = 1;
            }
        }
        while (next < count && known[next])
            next++;
        first = next;
    }
    for (i = 0; i < links; i++) {
        float through[12];
        rooms_compose(frame[link[i].to], link[i].m, through);
        for (k = 0; k < 12; k++) {
            if (!(fabsf(through[k] - frame[link[i].from][k]) < 0.05f)) {
                bad++;
                break;
            }
        }
    }
    return bad;
}

#endif
