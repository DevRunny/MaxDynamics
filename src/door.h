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

enum { MAX_CAB_PANELS = 16 };

typedef struct CabPanel {
    float center[3], half[3];
    float pitch; /* radians about cab X */
} CabPanel;

/* Rigid cab in level coordinates. The origin is at the driver's feet.
   The panels are boxes in this frame, including the floor. */
typedef struct CabSample {
    const void* key;
    float world[12];
    int count;
    CabPanel panel[MAX_CAB_PANELS];
} CabSample;

#ifdef __cplusplus
extern "C" {
#endif

int game_doors(DoorSample* out, int capacity);
/* 1 = valid pose, 0 = ordinary character, -1 = scripted cab unavailable. */
int game_cab(void* actor, CabSample* out);

#ifdef __cplusplus
}
#endif
#endif
