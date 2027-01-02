#ifndef MAXDYNAMICS_BODY_STEPS_H
#define MAXDYNAMICS_BODY_STEPS_H
#include "body_pool.h"
#include "step_floor.h"

namespace wounds {

// Animation callbacks supply poses only. Floor queries and permanent
// impressions are made once per game update, never per camera view.
class Footprints {
public:
    bool wet(void* actor, unsigned number) const;
    void pose(void* actor, unsigned number, void* top, bool left, V sole, V facing,
              float height, bool nativeStep = false);
    void advance(float dt, const BloodPools& pools);
    void forget(void* actor);
    void clear();
    struct Stats { unsigned poses, contacts, pickups, missedFloor, marks; };
    Stats stats() const { return counts; }
    const std::vector<PoolVertex>& vertices() const { return batch; }

private:
    struct Foot {
        V sole{}, facing{}, planted{};
        float height = 0, ink = 0, picked = 0;
        double contact = -1, check = 0, cueUntil = -1;
        bool pending = false, hint = false, down = false;
    };
    struct Walker {
        void* actor = nullptr;
        void* top = nullptr;
        unsigned number = 0;
        double seen = 0;
        Foot feet[2];
    };
    Walker walkers[64]{};
    unsigned serial = 0;
    Stats counts{};
    double clock = 0;
    StepFloor floor;
    std::vector<PoolVertex> batch;

    Walker& find(void* actor, unsigned number, void* top);
    void step(Walker& walker, bool left, const BloodPools& pools);
};

} // namespace wounds
#endif
