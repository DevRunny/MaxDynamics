#ifndef MAXDYNAMICS_STEP_FLOOR_H
#define MAXDYNAMICS_STEP_FLOOR_H

#include "body_mesh.h"

namespace wounds {

// Static room geometry for living actors. Probe on the game thread after
// the physics step. Share one cache between both feet and all actors.
class StepFloor {
public:
    void begin_frame();
    void clear();
    // Level coordinates, without a depth offset. Facing +Z gives right +X.
    bool project(V nearSole, V facing, V& center, V& normal, V& right, V& forward);

private:
    struct Face {
        V a, ab, ac, up;
        float inverse;
        bool height(V at, float& y) const;
    };
    struct Tile {
        std::vector<Face> faces;
        V origin{};
        float span = 0;
        unsigned used = 0, loaded = 0;
        bool place(V sole, V facing, V& center, V& normal, V& right, V& forward) const;
    };
    Tile tiles[8];
    unsigned frame = 1, scans = 0;
};

} // namespace wounds
#endif
