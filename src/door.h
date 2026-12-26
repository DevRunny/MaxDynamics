#ifndef MAXDYNAMICS_DOOR_H
#define MAXDYNAMICS_DOOR_H

/* The airlocks and elevators in Part 3 Chapter 3 have 79 separate leaves. */
enum { MAX_DOORS = 96 };

/* Rigid panel pose in level coordinates. X across the leaf, Y up, Z out
   of its face. The origin is at the center, not the hinge. */
typedef struct DoorSample {
    const void* key;
    float world[12];
    float half[3];
} DoorSample;

#ifdef __cplusplus
extern "C" {
#endif

int game_doors(DoorSample* out, int capacity);

#ifdef __cplusplus
}
#endif
#endif
