#ifndef MAXRAGDOLLS_ACTIVE_H
#define MAXRAGDOLLS_ACTIVE_H

#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include "bones.h"

// Only the live player's shoot dodge uses this rig. No game pointers are
// retained. All body transforms are in the common level coordinate system.
namespace active {
struct Pose {
    JPH::Mat44 world[RAGDOLL_PARTS];
};

struct Motion {
    float travel = 0, speed = 0;
    JPH::Quat chest = JPH::Quat::sIdentity(); // relative to the animation, in world space
};

bool start(const Pose& pose, int struck, JPH::Vec3Arg point, JPH::Vec3Arg normal,
    float speed, float drag);
Motion step(float seconds);
// Return the pelvis pivot in bone space. Pelvis rotation is in world
// space and the remaining joint deltas are in parent space.
JPH::Vec3 drive(const Pose& pose, JPH::Quat delta[RAGDOLL_PARTS]);
bool running();
void stop();
}
#endif
