#include "body_sim.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

namespace {
using namespace wounds;

void check(bool good, const char* message) {
    if (!good) {
        std::fprintf(stderr, "body simulation: %s\n", message);
        std::exit(1);
    }
}

constexpr Matrix room{{1,0,0, 0,1,0, 0,0,1, 1,2,-3}};
constexpr V normal{0,0,1};
constexpr Shot entry{{1,2.105f,-3}, {0,0,-1}, .03f, 0};

Sample triangle(V a, V b, V c) {
    auto skin = std::make_shared<Skin>();
    skin->bind = {{a,normal},{b,normal},{c,normal}};
    skin->tris = {{0,1,2}};
    skin->count = 1;
    skin->influences.resize(3);
    for (auto& vertex : skin->influences) vertex[0] = {1,0};
    return {skin, {room}};
}

Step actor() {
    Step step;
    // Two sections meet along the waist. The third is a separate layer of
    // clothing behind the first, along the path of the same bullet.
    step.samples.push_back(triangle({0,.35f,0}, {-.25f,0,0}, {.25f,0,0}));
    step.samples.push_back(triangle({.25f,0,0}, {-.25f,0,0}, {0,-.35f,0}));
    step.samples.push_back(triangle({0,.35f,-.05f}, {-.25f,0,-.05f}, {.25f,0,-.05f}));
    return step;
}

void run() {
    Step partial = actor();
    partial.samples[0].current = false;
    partial.shots.push_back(entry);
    solve(partial);
    check(partial.resolved == 1 && partial.added.faces == std::vector<unsigned>{2},
          "stale section does not steal a hit or change triangle numbering");
    Step a = actor(), b;
    b.samples = a.samples;
    a.shots = {entry, {{90,0,0},{0,0,-1},.03f,0}};
    solve(a);
    check(a.resolved == 1 && a.sim.mesh.streams.size() == 1, "one hit across all sections");
    check(!a.added.stamps.empty() && a.added.faces == std::vector<unsigned>{0}, "single initial face");
    check(a.sim.tris.size() == 3 && a.sim.tris[1].a == 3 && a.sim.tris[2].c == 8,
          "stable global triangle and vertex numbering");
    check(a.sim.mesh.weld.size() == 9 && a.sim.mesh.weld[1] == a.sim.mesh.weld[4] &&
          a.sim.mesh.weld[1] != a.sim.mesh.weld[7], "only a shared section seam connects");
    solve(b);
    check(!has_flow(b.sim.mesh) && b.samples[0].skin->bind[1].p.z == 0 && b.added.stamps.empty(),
          "two actors sharing the same skin stay isolated");
    const auto* world = a.sim.world.data();
    const auto* section = a.sim.section.data();
    Step next;
    next.samples = a.samples;
    next.sim = std::move(a.sim);
    next.dt = 2.5f;
    solve(next);
    check(!next.resolved && next.sim.world.data() == world && next.sim.section.data() == section,
          "reuse worker buffers for the next flow step");
    check(next.sim.mesh.streams[0].tri == 1 && next.added.faces == std::vector<unsigned>{1},
          "stream crosses a section boundary, only new faces reported");
    check(!next.added.stamps.empty() && next.added.prior == a.added.stamps.size() &&
          next.sim.written == a.added.stamps.size() + next.added.stamps.size(), "incremental replay data");
    next.dt = 0;
    solve(next);
    check(next.added.stamps.empty() && next.added.faces.empty(), "no replay on pause");
    Shot back = entry;
    back.point.z -= .05f;
    back.variant = 1;
    next.shots = {back};
    solve(next);
    check(next.resolved == 1 && next.added.faces == std::vector<unsigned>{2},
          "independently hit the rear layer");
    next.shots = {entry, entry};
    solve(next);
    check(next.resolved == 2 && next.added.faces.empty() &&
          next.added.stamps.size() == a.added.stamps.size() * 2,
          "a volley records separate marks without duplicating painted faces");
    next.shots.clear();
    next.dt = 10;
    solve(next);
    check(!has_flow(next.sim.mesh), "streams expire");
}

void check_brush(const Step& s, unsigned index) {
    const auto& brush = brushRegions[index];
    check(!s.added.stamps.empty(), "missing projected stamp");
    for (const auto& v : s.added.stamps)
        check(v.u*brushWidth >= brush.left-.001f && v.u*brushWidth <= brush.right+.001f &&
              v.v*brushHeight >= brush.top-.001f && v.v*brushHeight <= brush.bottom+.001f,
              "worker uses the selected sprite");
}

void calibers() {
    constexpr struct { int weapon; unsigned first; float radius; } rounds[] = {
        {3, berettaBrush, .021f}, {4, berettaBrush, .022f},
        {8, ingramBrush, .024f}, {9, ingramBrush, .025f},
        {10, coltBrush, .030f}, {5, eagleBrush, .040f}, {15, sniperBrush, .050f}
    };
    for (auto r : rounds) {
        for (unsigned seed = 0; seed < 6; ++seed) {
            Shot p = entry;
            p.set_bullet_brush(r.weapon, seed < 3 ? 1.f : 1000.f, seed);
            unsigned index = r.first + seed%3;
            check(p.variant == index && p.radius == r.radius, "bullet stamp independent of damage");
            Step s = actor();
            s.shots = {p};
            solve(s);
            check(s.resolved == 1 && s.added.faces == std::vector<unsigned>{0}, "one mark per round");
            check_brush(s, index);
            float previous = .1f;
            for (float range : {0.f, .5f, 3.f, 6.f, 9.f, 18.f, 90.f, 1.e15f}) {
                p.set_bullet_brush(r.weapon, 80, seed, range);
                check(p.variant == index && p.radius > 0 && p.radius < previous, "bullet falloff");
                previous = p.radius;
            }
            for (float range : {-1.f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
                p.set_bullet_brush(r.weapon, 80, seed, range);
                check(p.radius == r.radius, "unknown origin keeps nominal size");
            }
            p.head = true;
            p.set_bullet_brush(r.weapon, 0, seed);
            check(p.variant == index && p.radius == .78f*r.radius, "same stencil scaled for head");
        }
    }
    for (int weapon : {0, -1, 999}) for (unsigned seed = 0; seed < 6; ++seed) {
        Shot p = entry;
        p.set_bullet_brush(weapon, 10, seed);
        const unsigned expected = berettaBrush + seed % 3;
        check(p.variant == expected && p.effect() == Bullet &&
              std::abs(p.radius-.039f) < .00001f, "scripted round keeps its damage scale");
        Step s = actor();
        s.shots = {p};
        solve(s);
        check(s.resolved == 1, "resolve an unrecognized round");
        check_brush(s, expected);
        p.set_bullet_brush(weapon, std::numeric_limits<float>::quiet_NaN(), seed);
        check(p.variant == expected && p.radius == .035f, "invalid damage retains the Beretta stencil");
    }
    std::puts("Wounds: five bullet families, paired guns, projected variants and fallback OK");
}

void bruises() {
    for (bool bat : {false,true}) for (bool head : {false,true}) {
        for (float damage : {0.f,25.f,50.f,100.f}) {
            Shot p = entry;
            p.head = head;
            p.set_bruise(bat, damage, 0);
            float force = damage < 50.f ? damage / 50.f : 1.f;
            float expected = ((bat ? .092f : .078f) + .038f * force) * (head ? .76f : 1.f);
            check(std::abs(p.radius - expected) < 1e-6f, "double pipe and bat imprint, including head");
            check(std::abs(p.radius * p.bleedScale - .26f * (expected * .5f)) < 1e-7f,
                  "wider bruise keeps the original trickle size");
        }
    }
    for (bool bat : {false,true}) for (unsigned i = 0; i < 3; ++i) {
        Shot p = entry;
        p.point.y = 2.003f; // right beside a welded clothing boundary
        p.set_bruise(bat,40,i);
        unsigned region = (bat ? batBrush : pipeBrush) + i;
        check(p.variant == region && p.bleedScale > 0 && p.bleedScale < 1 && p.bruise(), "blunt impact profile");
        Step s = actor();
        s.samples[1].exposed = s.samples[2].exposed = true;
        s.shots = {p};
        solve(s);
        check(!s.resolved && s.added.stamps.empty() && !s.sim.mesh.vertices,
              "hit on clothing does not move onto skin behind or beside it");
        s.samples[0].exposed = true;
        s.samples[1].exposed = false;
        solve(s);
        check(s.resolved == 1 && s.added.faces == std::vector<unsigned>{0} &&
              s.samples[0].bruised && !s.samples[1].bruised && s.sim.mesh.streams.size() == 1,
              "one trickle from a skin bruise");
        check_brush(s,region);
        s.shots.clear();
        s.dt = .4f;
        solve(s);
        check_brush(s,3);
        check(!s.sim.painted[1] && !s.sim.painted[2] && s.sim.mesh.streams.front().tri == 0,
              "both the drop and its projected stroke stop at the clothing seam");
        s.dt = 0;
        Shot bullet = p;
        bullet.set_bullet_brush(5,30,1);
        s.shots = {bullet};
        solve(s);
        check(s.resolved == 1 && s.sim.painted[1] && s.sim.mesh.streams.size() == 2,
              "bullets still cross the same boundary");
        s.shots = {p};
        solve(s);
        check(s.resolved == 1 && s.sim.mesh.streams.size() == 3 && s.sim.mesh.sequence == 3,
              "one additional stream per bruise without resetting existing streams");
        Step panel = actor();
        panel.samples[0].exposed = true;
        p.point = entry.point;
        panel.shots = {p};
        panel.dt = .6f;
        solve(panel);
        check(panel.sim.mesh.streams.size() == 1 && panel.sim.mesh.streams.front().travelled > .01f &&
              panel.sim.mesh.streams.front().baseRadius < .003f, "narrow moving trail on open skin");
        Step full = actor();
        full.samples[0].exposed = true;
        full.sim.written = 1024 * 1024 / sizeof(StampVertex);
        full.shots = {p};
        solve(full);
        check(full.added.skipped && !full.samples[0].bruised && !has_flow(full.sim.mesh),
              "no stray blood if the bruise did not fit");
    }
    std::puts("Wounds: six pipe and bat variants, thin runoff, occlusion and material boundaries OK");
}

void bruise_colour() {
    for (bool bat : {false,true}) for (unsigned variant=0; variant<3; ++variant) {
        Step s = actor();
        s.samples[0].exposed = true;
        Shot p = entry;
        p.set_bruise(bat,45,variant);
        p.freshBruise = true;
        p.corpse = true;
        p.bleedScale = 0; // the colour must change even with dry wounds
        s.shots = {p};
        solve(s);
        check(s.corpseHits == 1 && s.sim.tints.size() == 1, "fresh postmortem mark");
        check_brush(s,(bat ? freshBatBrush : freshPipeBrush) + variant);
        auto original = s.added.stamps;
        s.shots.clear();
        s.dt = .40f;
        solve(s);
        check(s.added.stamps.empty() && s.sim.nextChange > 0, "fresh red persists");
        Atlas timeline;
        for (float dt : {.10f,2.50f}) {
            advance_fades(timeline,dt);
            s.samples[0].bones[0].m[9] += 9;
            s.dt = dt;
            solve(s);
            check_brush(s,p.variant);
            append_stamps(timeline,s.added);
            check(s.added.fades.size() == 1 && s.added.groups.front().opacity < 8,
                  "new bruise tint starts nearly transparent");
            check(s.added.stamps.size() == original.size() && s.added.faces.empty() &&
                  !s.resolved && !has_flow(s.sim.mesh), "age is not a second hit");
            for (size_t j=0; j<original.size(); ++j)
                check(original[j].x == s.added.stamps[j].x && original[j].y == s.added.stamps[j].y,
                      "colour stays on the exact animated patch");
        }
        check(!s.sim.aging() && timeline.fades.size() == 2, "overlapping bruise tint curves");
        auto previous = timeline.groups.back().opacity;
        check(timeline.groups.front().opacity > 100 && timeline.groups.front().opacity < 160,
              "partial colour at three seconds");
        for (int i=0; i<301; ++i) {
            advance_fades(timeline,1.f/60);
            auto next = timeline.groups.back().opacity;
            check(next >= previous && next-previous <= 2, "continuous bruise opacity at 60 FPS");
            previous = next;
        }
        check(timeline.fades.empty() && previous == 255, "fully aged bruise after eight seconds");
        Step old = actor();
        old.samples[0].exposed = true;
        p.freshBruise = false;
        old.shots = {p};
        solve(old);
        check_brush(old,p.variant);
        check(!old.sim.aging(), "legacy colour toggle");
    }
    std::puts("Wounds: animated red-to-purple bruises, fixed print, no repeated hit OK");
}

void heavy_and_cloth() {
    auto width = [](int weapon, float range, bool heavy) {
        Shot p = entry;
        p.set_bullet_brush(weapon,50,0,range);
        p.heavyBleeding = heavy;
        Step s = actor();
        s.shots = {p};
        solve(s);
        check(s.sim.mesh.streams.size() == 1, "one stream per wound");
        return s.sim.mesh.streams.front().radius;
    };
    check(width(15,0,true) > 1.6f*width(15,0,false) && width(3,8,true) == width(3,8,false),
          "only large cuts get broader runoff");
    for (bool pellet : {false,true}) {
        Step s = actor();
        s.samples[0].cloth = true;
        s.samples[1].exposed = true;
        Shot p = entry;
        if (pellet) p.set_pellet_brush(0,0,6);
        else p.set_bullet_brush(5,10,0,0);
        p.point.y = 2.01f;
        p.soak = true;
        p.bleedScale = 0;
        s.shots = {p};
        solve(s);
        check(s.sim.stains.size() == 1 && !has_flow(s.sim.mesh), "soaking is independent of drops");
        auto initial = s.added.stamps.size();
        s.shots.clear();
        s.dt = .02f;
        solve(s);
        check(s.added.stamps.empty() && s.sim.nextChange > 0, "no immediate halo");
        float last = 0;
        Atlas timeline;
        for (float dt : {.07f,.5f,1.f,1.45f}) {
            advance_fades(timeline,dt);
            s.samples[0].bones[0].m[9] += 3.f;
            s.dt = dt;
            solve(s);
            check_brush(s,soakBrush);
            append_stamps(timeline,s.added);
            check(s.added.fades.size() == 1 && s.added.groups.back().opacity < 6,
                  "new wet edge fades in from zero");
            for (const auto& g : s.added.groups)
                check(g.face == 0 && g.soaked && g.effect == p.effect(), "no spread over skin seam");
            float left = 1, right = 0;
            for (const auto& v : s.added.stamps) {
                if (left > v.x) left = v.x;
                if (right < v.x) right = v.x;
            }
            check(right-left > last, "growing footprint follows moving garment");
            last = right-left;
        }
        check(timeline.fades.size() == 2 && timeline.groups.front().opacity == 255,
              "only the leading edge is still developing");
        for (int i=0; i<180; ++i) {
            auto prev = timeline.groups.back().opacity;
            advance_fades(timeline,1.f/60);
            auto value = timeline.groups.back().opacity;
            check(value >= prev && value-prev <= 3,"gradual absorption at 60 FPS");
        }
        check(timeline.fades.empty() && timeline.groups.back().opacity == 255, "fabric dries after six seconds");
        check(s.sim.stains.empty() && s.sim.written > initial, "stain settles");
        solve(s);
        check(s.added.stamps.empty(), "dry fabric needs no updates");
        for (bool skin : {false, true}) {
            Step bare = actor();
            bare.samples[0].exposed = skin;
            bare.shots = {p};
            solve(bare);
            check(bare.resolved && bare.sim.stains.empty(), "no absorption on unknown surfaces or skin");
        }
        Step capped = actor();
        capped.samples[0].cloth = true;
        capped.shots.assign(50,p);
        solve(capped);
        check(capped.sim.stains.size() == 32, "bounded soak queue");
        capped.shots.clear();
        capped.dt = 7;
        capped.sim.written = 3*1024*1024 / (4*sizeof(StampVertex));
        solve(capped);
        check(capped.sim.stains.empty() && capped.added.stamps.empty() && capped.added.skipped,
              "growth respects the bullet reserve");
    }
    std::puts("Wounds: shot distances, one heavy stream, animated cloth, absorption stages and budget OK");
}

void area_damage() {
    Shot normalBurn = entry, deepBurn = entry;
    normalBurn.set_area_brush(true,30,1);
    deepBurn.set_area_brush(true,30,1,false,true);
    check(std::abs(deepBurn.radius/normalBurn.radius - 1.32f) < 1.e-5f &&
          deepBurn.bleedScale == 0 && deepBurn.variant == normalBurn.variant, "larger dry burns");
    deepBurn.head = true;
    deepBurn.set_area_brush(true,40,1,false,true);
    check(deepBurn.radius <= .098f,"enlarged burns still fit the head");
    Step layers = actor();
    Shot buried = entry;
    buried.point.z -= .05f;
    buried.set_area_brush(false,10,1);
    layers.shots = {buried};
    solve(layers);
    check(layers.blastMarks == 1 && layers.sim.painted[0] && !layers.sim.painted[2],
          "blast reaches the exposed coat instead of the inner panel");
    for (bool fire : {false,true}) {
        for (unsigned i = 0; i < 3; ++i) {
            Step s = actor();
            Shot p = entry;
            p.set_area_brush(fire, 1, i);
            float small = p.radius;
            p.set_area_brush(fire, 1000, i);
            unsigned index = (fire ? burnBrush : blastBrush) + i;
            check(p.variant == index && small > .07f && p.radius > small && p.radius <= .211f,
                  "area variants and bounded damage scaling");
            s.shots = {p};
            solve(s);
            check_brush(s,index);
            check(s.resolved == 1 && s.sim.mesh.streams.size() == (fire ? 0u : 1u),
                  "only the blast's central cut can bleed");
            check(s.sim.painted[0] && s.sim.painted[1] && !s.sim.painted[2],
                  "area mark crosses the waist but does not touch the separate panel behind it");
            Shot secondary = p;
            secondary.set_area_brush(fire, 1000, i+1, true);
            secondary.corpse = true;
            s.shots = {secondary};
            solve(s);
            check(secondary.radius < p.radius && s.corpseHits == 1 && s.added.faces.empty() &&
                  s.sim.mesh.streams.size() == (fire ? 0u : 1u), "dry secondary mark on corpse");
            check_brush(s,secondary.variant);
            s.shots.clear();
            s.dt = .6f;
            solve(s);
            if (fire) check(s.added.stamps.empty(), "dry fire leaves no per-frame work");
        }
    }
    Step s = actor();
    s.shots.assign(24,entry);
    solve(s);
    auto sequence = s.sim.mesh.sequence;
    Shot burn = entry;
    burn.set_area_brush(true,30,1);
    s.shots = {burn};
    solve(s);
    check(s.sim.mesh.sequence == sequence && s.sim.mesh.streams.size() == 24,
          "scorching does not evict blood streams");
    std::puts("Wounds: fire, blast, dry secondary stamps, seams and runoff OK");
}

void pellet_range() {
    for (int weapon : {6,7,11}) {
        float previous = .05f;
        for (float range : {0.f, 1.f, 3.f, 6.f, 9.f, 18.f, 90.f}) {
            Shot p = entry;
            p.set_pellet_brush(range,0,weapon);
            check(p.radius < previous && p.radius >= .007f, "shotgun model falloff");
            previous = p.radius;
        }
    }
    // Shotgun damage can be identical at every distance. The brush instead
    // follows the original flight distance and is saved with each impact.
    for (unsigned seed = 0; seed < 3; ++seed) {
        Shot p = entry;
        float last = 0;
        for (int i = 0; i <= 3500; ++i) {
            float metres = i / 100.f;
            p.set_pellet_brush(metres, seed);
            unsigned family = i < 300 ? pelletNear : i < 900 ? pelletMid : pelletFar;
            check(p.variant == family + seed, "three different sprites in each range band");
            check(.008f <= p.radius && p.radius <= .038f, "bounded radius");
            if (i) check(last > p.radius && last - p.radius < .00007f, "smooth falloff across both thresholds");
            last = p.radius;
        }
        for (float distance : {-1.f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
            p.set_pellet_brush(distance, seed);
            check(p.variant == pelletMid + seed && p.radius >= .011f && p.radius <= .0171f,
                  "unknown distance keeps previous pellet appearance");
        }
        p.set_pellet_brush(std::numeric_limits<float>::max(), seed);
        check(p.variant == pelletFar + seed && p.radius == .008f, "extreme finite distance");
    }

    float previousWidth = 1;
    for (float distance : {0.f, 6.f, 15.f}) {
        Step s = actor();
        Shot p = entry;
        p.set_pellet_brush(distance, 0);
        s.shots = {p};
        solve(s);
        check(s.resolved == 1 && s.sim.mesh.streams.size() == 1 &&
              s.added.faces == std::vector<unsigned>{0}, "one mark per pellet on the same panel");
        check_brush(s, p.variant);
        float width = s.sim.mesh.streams.front().baseRadius;
        check(width < previousWidth, "narrower runoff from smaller pellet marks");
        previousWidth = width;
    }
    std::puts("Wounds: continuous pellet falloff, nine sprites, unknown range and runoff OK");
}

void budget() {
    Step step = actor();
    constexpr size_t limit = 1024 * 1024 / sizeof(StampVertex);
    step.sim.written = limit * 3 / 4;
    step.shots = {entry};
    step.dt = .5f;
    solve(step);
    check(!step.added.stamps.empty() && step.added.skipped && step.sim.written <= limit,
          "flow respects reserve from earlier steps, bullet still fits");
    step.sim.written = limit - 1;
    step.dt = 0;
    solve(step);
    check(step.added.stamps.empty() && step.added.skipped == 1 && step.sim.written == limit - 1,
          "full history cannot exceed one MiB");
}

void invalid() {
    Step step = actor();
    step.samples[1].bones.clear();
    step.shots = {entry};
    solve(step);
    check(!step.resolved && step.added.stamps.empty() && !step.sim.mesh.vertices,
          "one invalid section must not renumber later triangles");
    step.samples[1].bones = {room};
    solve(step);
    check(step.resolved == 1, "valid sample recovers");
}

void head_and_body() {
    // One skin section contains the head and a hand in front of it. Vary
    // its place in the section list. A ray aimed low also meets the collar.
    for (unsigned order : {0u, 1u}) {
        auto face = std::make_shared<Skin>();
        face->count = 1;
        face->bind = {
            {{-.08f,-.08f,0},normal}, {{.08f,-.08f,0},normal},
            {{.08f,.08f,0},normal}, {{-.08f,.08f,0},normal},
            {{-.05f,-.04f,.13f},normal}, {{.05f,-.04f,.13f},normal}, {{0,.09f,.13f},normal}
        };
        face->tris = {{0,1,2},{2,3,0},{4,5,6}};
        face->influences.resize(7);
        for (unsigned i = 0; i < 7; ++i)
            face->influences[i][0] = {1, i < 4 ? 1u : 2u};
        Step s;
        s.samples.resize(2);
        s.samples[order] = {face, {room, room, room}};
        s.samples[1-order] = triangle({-.3f,-.3f,.11f},{.3f,-.3f,.11f},{0,.13f,.11f});
        Shot bullet{{1,2.01f,-2.87f}, {0,0,-1}, .03f, 0, true, false, true, {1,2,-3}};
        s.shots = {bullet};
        solve(s);
        check(s.headHits == 1 && !s.added.stamps.empty() && s.sim.mesh.streams.size() == 1,
              "head contact records one wound");
        check(s.sim.mesh.streams.front().tri == order + 1, "hit the face past the collar and hand");
        for (auto i : s.added.faces)
            check(i == order || i == order + 1, "avoid the nearer hand in the same material");
        // The entire rig has fallen over and moved to another room. The
        // native report contains only the pivot at the base of the head.
        Matrix fallen{{1,0,0, 0,0,-1, 0,1,0, 7,.25f,3}};
        for (auto& sample : s.samples)
            for (auto& matrix : sample.bones) matrix = fallen;
        bullet.joint = bullet.point = {7,.25f,3.096f};
        bullet.dir = {0,-1,0};
        bullet.corpse = true;
        s.shots = {bullet};
        auto before = s.sim.written;
        solve(s);
        check(s.headHits == 1 && s.corpseHits == 1 && s.sim.written > before &&
              s.sim.mesh.streams.size() == 2 && s.sim.mesh.streams.back().tri - order < 2,
              "wound on the fallen head appends marks");
    }
    Step fallen = actor();
    Shot capsule = entry;
    capsule.point.z = -1;
    capsule.joint = entry.point;
    capsule.anchored = capsule.corpse = true;
    fallen.shots = {capsule};
    solve(fallen);
    check(fallen.corpseHits == 1 && fallen.added.faces == std::vector<unsigned>{0}, "recover from a stale capsule estimate");
    capsule.joint.z = -1;
    fallen.shots = {capsule};
    solve(fallen);
    check(fallen.resolved == 0, "a distant miss must not pull the mark across the body");
    std::puts("Wounds: face, hands, collar, moved corpse and repeated impacts OK");
}

void turning() {
    // The animation rotates the skinned panel a quarter turn between shots.
    // Measure the position of the same material point after both snapshots.
    auto skin = std::make_shared<Skin>();
    for (unsigned j = 0; j < 4; ++j) {
        for (unsigned i = 0; i < 4; ++i) {
            skin->bind.push_back({{(i-1.5f)*.12f, (j-1.5f)*.12f, 0}, normal});
            unsigned k = j*4 + i;
            if (i && j) {
                skin->tris.push_back({k-5,k-4,k-1});
                skin->tris.push_back({k,k-1,k-4});
            }
        }
    }
    skin->count = 1;
    skin->influences.resize(skin->bind.size());
    for (auto& vertex : skin->influences) vertex[0] = {1,0};
    Step step;
    step.samples.push_back({skin,{room}});
    step.shots.push_back({{.98f,1.98f,-3}, {0,0,-1}, .045f, 0});
    const auto original = skin->bind;
    solve(step);
    check(step.resolved == 1 && !step.added.faces.empty(), "skinned panel receives a mark");
    const Atlas first = step.added;
    const auto source = step.sim.mesh.streams.front();
    std::vector<LayerVertex> before, after;
    layer(first, step.sim.world, step.sim.tris, before);
    step.samples[0].bones[0] = {{0,0,-1, 0,1,0, 1,0,0, 1,2,-3}};
    step.shots[0].point = {1,1.98f,-2.98f};
    step.shots[0].dir = {-1,0,0};
    solve(step);
    check(step.resolved == 1 && step.added.faces.empty() && !step.added.stamps.empty(),
          "the rotated panel receives another mark on the same faces");
    const auto& second = step.sim.mesh.streams.back();
    check(second.tri == source.tri && std::abs(second.bary.x - source.bary.x) < .00001f &&
          std::abs(second.bary.y - source.bary.y) < .00001f, "the same material point after rotation");
    layer(first, step.sim.world, step.sim.tris, after);
    check(before.size() == after.size() && !before.empty(), "visible layer follows the panel");
    for (unsigned i = 0; i < before.size(); ++i) {
        const auto& a = before[i];
        const auto& b = after[i];
        check(a.u == b.u && a.v == b.v && b.x == 1 && b.y == a.y &&
              std::abs(b.z - (-3 - (a.x - 1))) < .00001f, "stable UVs on the animated surface");
    }
    check(skin->bind.size() == original.size() && skin->tris.size() == 18 &&
          !std::memcmp(skin->bind.data(), original.data(), original.size()*sizeof(Vertex)),
          "positions and normals in the shared skin remain untouched");
}

void player_coat_mask() {
    // Paired upper-back triangles switch from one shoulder vertex to
    // two. A bone vote on the coat used to carve an M-shaped notch here.
    for (bool visible : {true,false}) for (bool soak : {false,true}) {
        Step step;
        auto cloth = std::make_shared<Skin>();
        cloth->bind = {{{-.08f,0,0},normal}, {{0,0,0},normal}, {{.08f,0,0},normal},
                       {{-.04f,.08f,0},normal}, {{.04f,.08f,0},normal},
                       {{-.12f,.08f,0},normal}, {{.12f,.08f,0},normal}};
        cloth->tris = {{0,1,3}, {1,2,4}, {1,4,3}, {0,3,5}, {2,6,4}};
        cloth->count = 1;
        cloth->influences.resize(cloth->bind.size());
        for (unsigned i=0;i<cloth->bind.size();++i) cloth->influences[i][0] = {1, i<3 ? 0u : 1u};
        step.samples.push_back({cloth,{room,room},true,false,false,true});
        auto face = triangle({-.02f,.26f,0},{.02f,.26f,0},{0,.29f,0});
        face.current = visible;
        face.playerMap = HeadMap::Face;
        step.samples.push_back(face);
        auto hand = triangle({.15f,.23f,0},{.19f,.23f,0},{.17f,.26f,0});
        hand.playerMap = HeadMap::Hand;
        step.samples.push_back(hand);
        step.maskHead = step.hasHead = true;
        step.headJoint = {1,2.29f,-3};
        for(float x : {-.04f,.04f}) {
            Shot hit{{1+x,2.024f,-3},{0,0,-1},.05f,sniperBrush};
            hit.bleedScale=0; hit.soak=soak;
            step.shots.push_back(hit);
        }
        solve(step);
        check(step.sim.bodyOnly.size()==7 && step.sim.bodyOnly[5].a == step.sim.bodyOnly[5].b &&
              step.sim.bodyOnly[6].a != step.sim.bodyOnly[6].b, "exclude just the dedicated player's face");
        for (unsigned i=0;i<5;++i)
            check(step.sim.painted[i] && step.sim.bodyOnly[i].a != step.sim.bodyOnly[i].b,
                  "all five coat triangles receive a contiguous projection");
        step.shots.clear();
        step.ageDt = 6.1f;
        solve(step);
        check(!step.sim.painted[5] && !step.sim.painted[6], "no leakage onto face or hand");
        step.samples[1].current = true;
        step.maskHead = false;
        step.shots = {{{1,2.26f,-3},{0,0,-1},.02f,0,true,true,true,step.headJoint}};
        solve(step);
        check(step.headHits == 1 && step.sim.painted[5],"player face unlocked after death");
    }
    std::puts("Wounds: continuous coat across the shoulders, hidden face, disabled soak and death OK");
}

void player_face() {
    // Skin, hand and collar share a material. The collar has a split edge at
    // the jaw. Even a wide stamp and inverted gravity cannot stain the face
    // until the death frame, while the near hand can still be hit.
    auto skin = std::make_shared<Skin>();
    skin->bind = {
        {{-.06f,-.06f,0},normal}, {{.06f,-.06f,0},normal},
        {{.06f,.06f,0},normal}, {{-.06f,.06f,0},normal},
        {{-.04f,-.03f,.14f},normal}, {{.04f,-.03f,.14f},normal}, {{0,.07f,.14f},normal},
        {{.06f,-.06f,0},normal}, {{-.06f,-.06f,0},normal}, {{0,-.31f,0},normal}
    };
    skin->tris = {{0,1,2},{2,3,0},{4,5,6},{7,8,9}};
    skin->count = 1;
    skin->influences.resize(skin->bind.size());
    for (unsigned i = 0; i < skin->bind.size(); ++i)
        skin->influences[i][0] = {1, i<4 ? 1u : i<7 ? 2u : 0u};
    Step live;
    live.samples.push_back({skin,{room,room,room}});
    live.maskHead = live.hasHead = true;
    live.headJoint = {1,2,-3};
    Shot head{{1,2,-3},{0,0,-1},.03f,0,true,false,true,live.headJoint};
    Shot hand{{1,2,-2.86f},{0,0,-1},.013f,4};
    Shot collar{{1,1.936f,-3},{0,0,-1},.045f,1};
    live.shots = {head,hand,collar};
    solve(live);
    check(live.resolved == 2 && !live.headHits && live.sim.mesh.streams.size() == 2,
          "only hand and collar start streams while the player is alive");
    check(live.sim.painted == std::vector<unsigned char>{0,0,1,1},
          "a hand is not part of the face and the collar cannot bleed across the seam");
    for (bool fire : {true,false}) {
        Shot area = collar;
        area.set_area_brush(fire,100,2);
        live.shots = {area};
        solve(live);
        check(live.resolved == 1 && !live.sim.painted[0] && !live.sim.painted[1],
              "broad burn and blast beside the jaw respect the living player face mask");
    }
    live.shots.clear();
    live.hasHead = false;
    for (auto& m : live.samples[0].bones) m.m[0] = m.m[4] = -1;
    live.dt = 1;
    solve(live);
    check(!live.sim.painted[0] && !live.sim.painted[1], "the head mask follows the rig during runoff");
    live.maskHead = false;
    live.shots = {head};
    live.dt = 0;
    solve(live);
    check(live.headHits == 1 && (live.sim.painted[0] || live.sim.painted[1]),
          "death unlocks the original face indices without disturbing existing marks");
    check(live.sim.painted[2] && live.sim.painted[3], "body marks persist after death");
}

void face_burn() {
    // A dense curved front, a sparse back, and a raised hand on the same
    // texture as the NPC's face. Test both object and character axes.
    for (bool player : {false,true}) for (bool raw : {false,true}) {
        Step s;
        auto head = std::make_shared<Skin>();
        auto point = [&](float x, float y, float z) {
            head->bind.push_back({raw ? V{x,-z,-y} : V{x,y,z},normal});
        };
        for (int y=0;y<5;++y) for (int x=0;x<5;++x) {
            point(.04f*(x-2), .125f-.0625f*y, .11f-.014f*(x-2)*(x-2));
            if (x && y) {
                unsigned j = unsigned(head->bind.size()-1);
                head->tris.push_back({j-6,j-1,j-5});
                head->tris.push_back({j-5,j-1,j});
            }
        }
        point(-.075f,-.08f,-.10f); point(.075f,-.08f,-.10f); point(0,.115f,-.11f);
        head->tris.push_back({25,26,27});
        if (!player) {
            point(-.045f,.03f,.14f); point(.045f,.01f,.14f); point(0,-.055f,.14f);
            head->tris.push_back({28,29,30});
        }
        head->count = 1;
        head->influences.resize(head->bind.size());
        for (unsigned j=0;j<head->bind.size();++j) head->influences[j][0] = {1,j<28 ? 1u : 2u};
        s.samples.push_back({head,{room,room,room},true,true});
        if (player) s.samples.front().playerMap = HeadMap::Face;
        Sample collar = triangle({-.12f,-.12f,0},{.12f,-.12f,0},{0,-.08f,0});
        collar.cloth = true;
        s.samples.push_back(collar);
        Shot p{{1,2,-3},{},0,0,true,true,true,{1,2,-3}};
        p.set_area_brush(true,30,1,true,true);
        s.shots = {p};
        s.maskHead = true;
        solve(s);
        check(!s.resolved && s.added.stamps.empty(), "disabled face burns stay masked");
        s.maskHead = false;
        s.sim.written = Atlas::budget-16;
        solve(s);
        check(!s.resolved && s.added.skipped == 1 && s.added.stamps.empty() &&
              s.added.groups.empty() && s.added.faces.empty(), "no partial face at the budget boundary");
        s.sim.written = 0;
        solve(s);
        check(s.resolved==1 && s.headHits==1 && s.corpseHits==1 && !has_flow(s.sim.mesh) &&
              s.added.fixedOpacity && !s.added.groups.empty(), "one dry full-face burn");
        check(s.sim.painted[3] && s.sim.painted[9] && s.sim.painted[14] && s.sim.painted[27],
              "forehead, both cheeks and chin covered by one projection");
        for (const auto& g : s.added.groups)
            check(g.face<32 && g.effect==(Burn|Head) && g.opacity==188 &&
                  bool(g.first)==(&g==s.added.groups.data()), "one translucent print, no collar, hand or rear");
        auto stamps = s.added.stamps;
        for (auto& m : s.samples.front().bones)
            m = Matrix{{1,0,0,0,0,-1,0,1,0,1,2,-3}};
        solve(s);
        check(s.added.stamps.size() == stamps.size() &&
              !std::memcmp(stamps.data(),s.added.stamps.data(),stamps.size()*sizeof(StampVertex)),
              "unknown source preserves the facial projection on a rotating head");
        s.shots.front().set_area_brush(true,30,1,true,false);
        check(!s.shots.front().faceBurn, "ordinary heat retains the local stamp");
    }
}

void directional_burn() {
    auto head=std::make_shared<Skin>();
    constexpr int cols=16, rows=10;
    for (int j=0; j<=rows; ++j) for (int i=0; i<cols; ++i) {
        float u = i * (6.2831853f / cols), v = (rows/2-j)*.30f;
        V n{std::sin(u)*std::cos(v),std::sin(v),std::cos(u)*std::cos(v)};
        head->bind.push_back({{n.x*.082f,n.y*.126f,n.z*.10f},n});
        if (j) {
            unsigned a=j*cols+i, b=j*cols+(i+1)%cols;
            head->tris.push_back({a-cols,a,b-cols});
            head->tris.push_back({b-cols,a,b});
        }
    }
    head->count=1;
    head->influences.resize(head->bind.size());
    for (auto& f:head->influences) f[0]={1,0};
    Step step;
    step.samples.push_back({head,{room},true,true});
    step.samples.front().playerMap=HeadMap::Face;
    Shot p{{1,2,-3},{},0,0,true,true,true,{1,2,-3}};
    p.set_area_brush(true,30,1,false,true);
    auto covered = [&](V direction) {
        for (auto& g:step.added.groups) {
            Tri t=head->tris[g.face];
            float alignment = 0;
            for (auto v : {t.a,t.b,t.c}) {
                V n=head->bind[v].n;
                alignment += n.x*direction.x+n.y*direction.y+n.z*direction.z;
            }
            if (alignment > 3*.93f) return true;
        }
        return false;
    };
    for (V source : {V{0,0,1},V{0,0,-1},V{1,0,0},V{-1,0,0},V{0,1,0},V{0,-1,0}}) {
        p.dir={-source.x,-source.y,-source.z};
        step.shots={p};
        solve(step);
        check(step.headHits==1 && !step.fatalApplied && covered(source) && !covered(p.dir),
              "a directional burn stays on the exposed side of the skull");
    }
    p.dir={0,0,-1};
    p.point={1.082f,2,-3};
    step.shots={p};
    solve(step);
    check(covered({1,0,0}) && !covered({-1,0,0}),"an actual ear contact wins over a general heat direction");
    auto imprint=step.added.stamps;
    step.samples.front().bones[0]=Matrix{{0,0,1,0,1,0,-1,0,0,1,2,-3}};
    p.point=p.joint;
    step.shots={p};
    solve(step);
    check(covered({1,0,0}) && !covered({-1,0,0}) && imprint.size()==step.added.stamps.size(),
          "the same ear faces a frontal source after a quarter turn");
    p.fatalFire=true;
    p.set_area_brush(true,25,2,false,false);
    step.shots={p};
    step.samples.front().current=false;
    solve(step);
    check(!step.fatalApplied && !step.resolved,"hidden head leaves a fatal burn pending");
    step.samples.front().current=true;
    solve(step);
    check(step.fatalApplied && step.resolved==1 && step.headHits==1 && covered({0,0,1}) && covered({0,0,-1}) &&
          covered({1,0,0}) && covered({-1,0,0}),"fatal fire covers the face and wraps the sides and rear");
    check(step.added.groups.front().opacity==188 && step.added.groups.back().opacity<188,
          "lighter wrap at the back");
    step.maskHead=true;
    solve(step);
    check(!step.fatalApplied && !step.resolved,"head settings still suppress fatal burns");
    step.shots.clear();
    step.fatalApplied=true;
    solve(step);
    check(!step.fatalApplied,"the result flag never carries into an idle step");
}

void touching_limbs() {
    Step step = actor();
    step.samples[1] = triangle({.25f,0,.05f}, {-.25f,0,.05f}, {0,-.35f,.05f});
    // The animation coincides exactly along the candidate edge. The two
    // sections are separated by 5 cm in the bind pose.
    step.samples[1].bones.front().m[11] -= .05f;
    step.shots = {entry};
    step.dt = 2.5f;
    solve(step);
    check(step.resolved == 1 && step.sim.world[1].p.z == step.sim.world[4].p.z,
          "first hit captured with two touching sections");
    check(step.sim.mesh.weld.empty() && step.sim.mesh.streams.front().tri == 0 &&
          step.added.faces == std::vector<unsigned>{0}, "no flow or marks on an unrelated limb");
}
} // namespace

int main() {
    run();
    calibers();
    heavy_and_cloth();
    bruises();
    bruise_colour();
    area_damage();
    pellet_range();
    budget();
    invalid();
    head_and_body();
    player_face();
    player_coat_mask();
    face_burn();
    directional_burn();
    turning();
    touching_limbs();
    std::puts("body simulation: section seams, actor isolation, animated UVs and incremental atlas passed");
    return 0;
}
