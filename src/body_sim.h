#ifndef MAXDYNAMICS_BODY_SIM_H
#define MAXDYNAMICS_BODY_SIM_H

#include "body_atlas.h"
#include "body_skin.h"
#include <memory>

namespace wounds {

struct Shot {
    V point, dir;
    float radius;
    unsigned variant;
    bool head = false, corpse = false, anchored = false;
    V joint{}; // position of the reported bone in the captured pose
    float bleedScale = 1;
    bool heavyBleeding = false, soak = false, freshBruise = false;
    bool faceBurn = false; // only the stronger fire profile, used for a reported head hit
    bool fatalFire = false; // a fire death always burns the face, even with no source vector

    // Choose once at impact, before the victim moves or a head shot is held.
    void set_bullet_brush(int weapon, float damage, unsigned seed, float rangeMeters = -1.f);
    void set_pellet_brush(float rangeMeters, unsigned seed, int weapon = 7);
    void set_area_brush(bool fire, float damage, unsigned seed, bool secondary = false,
                        bool stronger = false);
    void set_bruise(bool bat, float damage, unsigned seed);
    Effect effect() const {
        if (variant >= pipeBrush && variant < soakBrush) return variant < batBrush ? Pipe : Bat;
        if (variant >= freshPipeBrush && variant < brushCount) return variant < freshBatBrush ? Pipe : Bat;
        if (variant >= blastBrush && variant < pipeBrush) return Blast;
        if (variant >= burnBrush && variant < blastBrush) return Burn;
        if (variant >= pelletMid && variant < berettaBrush) return Pellet;
        return Bullet;
    }
    bool bruise() const { return (effect() & Bruise) != 0; }
    unsigned char tags() const { return effect() | (head ? Head : 0); }
};

struct Sample {
    std::shared_ptr<const Skin> skin;
    std::vector<Matrix> bones;
    bool current = true;
    bool exposed = false; // confirmed skin texture of this primitive instance
    bool bruised = false; // set by the worker for draw-time material checks
    bool cloth = false; // explicitly identified clothing, never inferred from !exposed
    HeadMap playerMap = HeadMap::Unknown;
};

struct Stain {
    Mark source;
    unsigned section;
    float age = 0;
    unsigned stage = 0;
};

struct BruiseTint {
    std::vector<StampVertex> stamps;
    std::vector<StampGroup> groups;
    unsigned section;
    float age = 0;
    unsigned stage = 0;
};

// One fixed sequence of sections per object. Replace on a topology change.
struct Sim {
    MeshState mesh;
    std::vector<Tri> tris;
    // Same numbering, with the head clipped from hits and runoff for the
    // living player or when head wounds have been switched off.
    std::vector<Tri> bodyOnly;
    unsigned faceSections = 0;
    std::vector<unsigned char> painted;
    std::size_t written = 0; // previous stamp vertices, not bytes
    std::vector<Stain> stains;
    std::vector<BruiseTint> tints;
    bool aging() const { return !stains.empty() || !tints.empty(); }
    float nextChange = 0; // time to the next visible change when no drops are active

    // Reuse temporary buffers between worker steps while blood is flowing.
    std::vector<Vertex> world, section;
    std::vector<Mark> marks;
};

struct Step {
    std::vector<Sample> samples;
    std::vector<Shot> shots;
    float dt = 0;
    float ageDt = -1.f; // if supplied, account for idle time separately from short drop steps
    Sim sim;
    Atlas added;
    unsigned resolved = 0;
    unsigned headHits = 0, corpseHits = 0, blastMarks = 0;
    bool maskHead = false, hasHead = false;
    V headJoint{};
    bool fatalApplied = false;
};

// Consume only owned snapshots. Carry sim into the next step.
void solve(Step& step);

} // namespace wounds
#endif
