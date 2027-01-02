#ifndef MAXDYNAMICS_BODY_POOL_H
#define MAXDYNAMICS_BODY_POOL_H

#include <memory>
#include <vector>
#include "body_render.h"
#include "body_mesh.h"
#include "ragdoll.h"

namespace wounds {

// All inputs and output triangles are in level space. Probe is synchronous
// and is used only while advancing, never from a D3D callback.
class BloodPools {
public:
    using Probe = decltype(&ragdoll_pool_floor);
    BloodPools();
    ~BloodPools();
    void advance(float dt, const RagdollPoolContact* contacts, unsigned count, Probe probe);
    void forget(void* character);
    void clear();
    bool has_pools() const;
    bool nearby(V root, float reach = 1.15f) const;
    float coverage(V sole, float planeTolerance = .026f) const;
    const std::vector<PoolVertex>& vertices() const;

private:
    struct State;
    std::unique_ptr<State> state;
};

} // namespace wounds
#endif
