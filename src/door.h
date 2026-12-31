#ifndef MAXDYNAMICS_DOOR_H
#define MAXDYNAMICS_DOOR_H

/* The airlocks and elevators in Part 3 Chapter 3 have 79 separate leaves. */
enum { MAX_DOORS = 96 };

/* Cached once per level. A count of zero denotes a solid rectangular
   panel. Cabins and irregular movers keep their actual openings. */
enum { MAX_PLATFORMS = 24, MAX_PLATFORM_TRIANGLES = 1536 };
typedef struct PlatformMesh {
    unsigned revision;
    int count;
    float triangle[MAX_PLATFORM_TRIANGLES][9];
} PlatformMesh;

/* A native character collider can reject an animation step. Both poses
   are valid only until the game rolls it back. */
typedef struct DoorBlock {
    void* actor;
    float accepted[12], attempted[12];
    float counterSpeed; /* Max pressing against the opener on the far side */
} DoorBlock;

/* Rigid panel pose in level coordinates. X across the leaf, Y up, Z out
   of its face. The origin is at the center, not the hinge. */
typedef struct DoorSample {
    const void* key;
    float world[12];
    float half[3];
    const PlatformMesh* platform;
    const DoorBlock* blocked; /* borrowed for this physics update only */
    int playerPush; /* signed outward direction along panel Z, zero without Max */
} DoorSample;

enum { MAX_CAB_PANELS = 20, CAB_RIDE = 3, CAB_COUNT = 3 };

typedef struct CabPanel {
    float center[3], half[3];
    float pitch; /* radians about cab X */
} CabPanel;

/* Rigid cab in level coordinates. The origin is at the driver's feet.
   The panels are boxes in this frame, including the floor. */
typedef struct CabSample {
    const void* key;
    float world[12];
    int count, openDeck;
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
