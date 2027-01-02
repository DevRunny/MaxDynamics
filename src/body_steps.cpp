#include "body_steps.h"
#include "body_sole.h"
#include <algorithm>
#include <cmath>

namespace wounds {
namespace {
constexpr unsigned printLimit = 96;
constexpr float lift = .0015f;

V offset(V a, V d, float amount) {
    return {a.x+amount*d.x, a.y+amount*d.y, a.z+amount*d.z};
}
float distanceSq(V a, V b) {
    float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
    return x*x+y*y+z*z;
}
bool valid(V p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

// The pool already knows its clipped outline and support plane. Contact
// must not require another copy of the room mesh beneath the entire shoe.
float pickup(const BloodPools& pools, V c, V right, V forward) {
    auto sample = [&](V p) { return pools.coverage(p,.103f); };
    float sum = sample(c) + sample(offset(c,forward,.112f))
        + sample(offset(c,forward,-.11f)) + sample(offset(c,right,.041f)) + sample(offset(c,right,-.041f));
    return std::sqrt(sum*.2f);
}
} // namespace

bool Footprints::wet(void* actor, unsigned number) const {
    for (const auto& w : walkers)
        if (w.actor==actor && w.number==number)
            return w.feet[0].ink>0 || w.feet[1].ink>0;
    return false;
}

Footprints::Walker& Footprints::find(void* actor, unsigned number, void* top) {
    Walker* oldest = walkers;
    for (auto& w : walkers) {
        if (w.actor==actor) {
            if (w.number==number && w.top==top) return w;
            oldest = &w;
            break;
        }
        if (!w.actor || (oldest->actor && w.seen<oldest->seen)) oldest = &w;
    }
    *oldest = {};
    oldest->actor = actor;
    oldest->number = number;
    oldest->top = top;
    return *oldest;
}

void Footprints::pose(void* actor, unsigned number, void* top, bool left, V sole, V facing,
                      float height, bool nativeStep) {
    if (!actor || !top || !valid(sole) || !valid(facing) || !std::isfinite(height)) return;
    ++counts.poses;
    Walker& w = find(actor,number,top);
    Foot& f = w.feet[left];
    if (w.seen && distanceSq(sole,f.sole)>2.5f*2.5f && (f.contact>=0 || f.ink>0))
        f = {};
    w.seen = clock;
    f.pending = true;
    f.sole = sole;
    f.facing = facing;
    f.height = height;
    f.hint |= nativeStep;
}

void Footprints::step(Walker& walker, bool left, const BloodPools& pools) {
    Foot& f = walker.feet[left];
    if (!f.pending) return;
    // At a run the snow notification can precede ground contact by several
    // animation frames. Consume it only when the boot actually comes down.
    if (f.hint) f.cueUntil = clock+.135;
    bool hint = clock <= f.cueUntil;
    f.hint = f.pending = false;
    // Hysteresis keeps a planted foot from making a new contact on each
    // animation sample. The snow event is a hint, never a floor substitute.
    if (f.height > .071f || f.height < -.16f) {
        f.down = false;
        f.check = 0;
        return;
    }
    float travel = distanceSq(f.sole,f.planted);
    double elapsed = clock-f.contact;
    bool moved = f.contact<0 || (elapsed>=.105 && travel>.105f*.105f);
    // Some slow, wounded and strafing clips slide a low foot along the
    // ground without ever raising the midpoint by seven centimetres.
    bool stride = elapsed>=.29 && travel>.53f*.53f;
    bool landing = moved && (!f.down || hint || stride) && f.height <= (hint ? .07f : .052f);
    if (!landing && (f.height>.052f || clock<f.check || f.ink>=.999f)) return;
    auto land = [&] {
        ++counts.contacts;
        f.contact = clock;
        f.planted = f.sole;
        f.down = true;
        f.picked = 0;
        f.cueUntil = -1;
    };
    // Check a low shoe even if it originally landed just outside the rim.
    // A sliding foot or a growing puddle can make contact mid-stance.
    if (pools.nearby(f.sole,.22f)) {
        V right{f.facing.z,0,-f.facing.x};
        float fresh = pickup(pools,f.sole,right,f.facing);
        f.check = clock + (f.down && travel<.01f*.01f ? .12 : .024);
        if (fresh>0) {
            if (landing || !f.down) land();
            if (fresh > f.picked) {
                if (!f.picked) ++counts.pickups;
                f.ink = std::max(f.ink,fresh);
                f.picked = fresh;
            }
            return;
        }
    }
    if (!landing || !f.ink) return;
    V center, normal, right, forward;
    if (!floor.project(f.sole,f.facing,center,normal,right,forward) ||
        std::abs((center.y-f.sole.y)*normal.y)>.145f) {
        ++counts.missedFloor;
        return;
    }
    land();
    ++counts.marks;
    unsigned first = (serial%printLimit)*soleVertices;
    if (first==batch.size()) batch.resize(first+soleVertices);
    ++serial;
    sole_print(batch.data()+first,offset(center,normal,lift),right,forward,left,f.ink,
               serial*0x9e3779b9u + walker.number);
    // Each sole has its own supply. The supporting foot transfers most
    // of the blood. The lifted one loses a little between impressions.
    auto fade = [](Foot& shoe, float keep) {
        shoe.ink *= keep;
        if (shoe.ink < .105f) shoe.ink = 0;
    };
    fade(f,.63f);
    fade(walker.feet[!left],.86f);
}

void Footprints::advance(float dt, const BloodPools& pools) {
    if (!(dt>0) || !std::isfinite(dt)) {
        for (auto& w : walkers) for (auto& f : w.feet) f.pending = f.hint = false;
        return;
    }
    clock += std::min(dt,.25f);
    floor.begin_frame();
    for (auto& w : walkers) {
        if (!w.actor) continue;
        if (clock-w.seen>1.5) { w = {}; continue; }
        step(w,false,pools);
        step(w,true,pools);
    }
}

void Footprints::forget(void* actor) {
    for (auto& w : walkers) if (w.actor==actor) w = {};
}
void Footprints::clear() {
    counts = {};
    floor.clear();
    for (auto& w : walkers) w = {};
    batch.clear();
    serial = 0;
    clock = 0;
}
} // namespace wounds
