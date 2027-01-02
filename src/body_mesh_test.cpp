#include "body_mesh.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
using namespace wounds;
using Pose = std::vector<Vertex>;
using Faces = std::vector<Tri>;

void check(bool good, const char* message) {
    if (!good) {
        std::fprintf(stderr, "body mesh: %s\n", message);
        std::exit(1);
    }
}

bool near(float a, float b, float tolerance = 0.00001f) { return std::abs(a - b) <= tolerance; }
bool near(V a, V b) { return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z); }
V roll(V a) { return {-a.y, a.x, a.z}; }
V tilt(V a) { return {a.x, .5f*a.y - .8660254f*a.z, .8660254f*a.y + .5f*a.z}; }
V flat(V a) { return {a.x, a.z, -a.y}; }
constexpr V front{0,0,1}, shot{0,0,-1};

struct Panel {
    Pose v = {{{-.2f,-.4f,0},front}, {{.2f,-.4f,0},front},
              {{-.2f,.4f,0},front}, {{.2f,.4f,0},front}};
    Faces faces = {{2,0,3}, {3,0,1}};
    MeshState state;
    std::vector<Mark> marks;
    void split() {
        v.push_back(v[3]);
        v.push_back(v[0]);
        faces[1] = {4,5,1};
    }
    void rotate(V (*fn)(V)) {
        for (Vertex& vertex : v) {
            vertex.p = fn(vertex.p);
            vertex.n = fn(vertex.n);
        }
    }
    void wound(V p, float radius = 0.03f) {
        Contact at;
        check(locate(v, faces, p, shot, at), "contact");
        check(hit(state, v, faces, at, radius, marks), "hit");
    }
    void step(float dt) { flow(state, v, faces, dt, marks); }
};

void location() {
    Panel p;
    // The reported point is nearer the back than the entry face.
    for (unsigned i = 0; i < 4; ++i) {
        V corner = p.v[i].p;
        corner.z = -.02f;
        p.v.push_back({corner, shot});
    }
    p.faces.push_back({6,4,7});
    p.faces.push_back({7,4,5});
    Contact at;
    check(locate(p.v, p.faces, {0,.1f,-.018f}, {0,0,-10}, at) && at.tri == 0 &&
          near(at.p, {0,.1f,0}) && near(at.n, front), "nearest entry along the bullet direction");
    check(locate(p.v, p.faces, {.205f,.12f,0}, {}, at) &&
          near(at.p, {.2f,.12f,0}), "off-edge estimate clamps to the surface");
    check(!locate(p.v, p.faces, {3,0,0}, shot, at), "reject distant estimates");
    check(!locate(p.v, {{1,1,1}, {0,0,100}}, {}, shot, at), "skip invalid faces");
    check(!locate(p.v, p.faces, {0,0,std::numeric_limits<float>::infinity()}, shot, at), "reject nonfinite inputs");
    check(!hit(p.state, p.v, p.faces, at, .02f, p.marks) && p.marks.empty(),
          "an invalid contact cannot create a mark");
    p.wound({-.19f,-.39f,0});
    check(p.marks.size() == 1 && p.marks.front().at.tri < 2, "one mark on the entry surface");
}

void repeated_hits() {
    Panel p;
    p.split();
    const Pose original = p.v;
    const Faces faces = p.faces;
    for (unsigned i = 0; i < 48; ++i) p.wound({0,.02f,0});
    check(p.state.streams.size() == 24 && p.marks.size() == 48, "burst caps streams, retains all marks");
    check(p.state.weld.size() == 6 && p.state.weld[0] == p.state.weld[5] &&
          p.state.weld[3] == p.state.weld[4], "connect both endpoints of a split edge");
    check(p.state.neighbors[0].a == 1 && p.state.neighbors[1].c == 0, "bidirectional seam neighbors");
    for (const auto& m : p.marks)
        check(m.wound && near(m.at.p, {0,.02f,0}) && near(m.at.n, front), "same contact on a coarse face");
    check(p.state.streams[0].seed != p.state.streams[1].seed, "identical hits have distinct paths at capacity");
    p.step(1);
    check(p.v.size() == original.size() && p.faces.size() == faces.size() &&
          !std::memcmp(p.v.data(), original.data(), p.v.size()*sizeof(Vertex)) &&
          !std::memcmp(p.faces.data(), faces.data(), p.faces.size()*sizeof(Tri)),
          "hits and flow preserve positions, normals and indices");
    auto changed = p.v;
    changed.pop_back();
    auto count = p.marks.size();
    Contact at = p.marks.front().at;
    check(!hit(p.state, changed, p.faces, at, .02f, p.marks), "reject vertex count change");
    flow(p.state, changed, p.faces, .3f, p.marks);
    check(p.marks.size() == count, "invalid pose cannot advance the flow");
}

void micro_seams() {
    // At a split vertical edge a sort by X can see A, B, A', B'. Test
    // either sign of the offset and seams crossing grid cell boundaries.
    auto split = [](V gap, V (*rotate)(V), bool join) {
        Panel p;
        p.v = {{{0,-.08f,0},front}, {{0,.08f,0},front}, {{-.08f,0,0},front},
               {{0,.08f,0},front}, {{0,-.08f,0},front}, {{.08f,0,0},front}};
        p.faces = {{0,1,2}, {3,4,5}};
        for (unsigned i : {3u,4u,5u}) {
            V& q = p.v[i].p;
            q = {q.x+gap.x,q.y+gap.y,q.z+gap.z};
        }
        if (rotate) p.rotate(rotate);
        Contact at{0,{0,0,1},p.v[2].p,p.v[2].n};
        check(hit(p.state,p.v,p.faces,at,.04f,p.marks), "split edge sample");
        const auto& n = p.state.neighbors;
        if (join) {
            check(n[0].c == 1 && n[1].c == 0 && !p.state.weld.empty() &&
                  p.state.weld[0] == p.state.weld[4] && p.state.weld[1] == p.state.weld[3],
                  "both endpoints meet despite interleaved vertices");
        } else {
            check(n[0].c == ~0u && n[1].c == ~0u && p.state.weld.empty(),
                  "reject neighboring surfaces beyond the Euclidean tolerance");
        }
    };
    for (float d : {-.00005f, .00005f}) {
        split({d,0,0},nullptr,true);
        split({d,0,0},roll,true);
        split({d,0,0},tilt,true);
        split({d,0,0},flat,true);
        split({d,d,d},nullptr,true);
    }
    split({.0001f,0,0},nullptr,true);
    split({.000101f,0,0},nullptr,false);
    split({.00008f,0,.00008f},nullptr,false);
    split({0,0,-.00011f},roll,false);

    Panel drip;
    drip.v = {{{.08f,0,0},front}, {{-.08f,0,0},front}, {{0,.08f,0},front},
              {{-.08f,-.00005f,0},front}, {{.08f,-.00005f,0},front}, {{0,-.08f,0},front}};
    drip.faces = {{0,2,1}, {3,5,4}};
    drip.wound({0,.012f,0});
    drip.step(2);
    check(drip.marks.back().at.tri == 1, "trickle travels across the split edge");

    // Both endpoints near the third, unrelated surface are 0.16 mm
    // apart. Sharing a search key alone cannot connect the two edges.
    Panel layers;
    layers.v = {{{0,0,0},front}, {{-.1f,.2f,0},front}, {{-.1f,.1f,0},front},
                {{-.00008f,0,0},front}, {{0,.08f,0},front}, {{-.08f,0,0},front},
                {{0,.08f,0},front}, {{.00008f,0,0},front}, {{.08f,0,0},front}};
    layers.faces = {{0,1,2}, {3,4,5}, {6,7,8}};
    layers.wound({-.02f,.01f,0});
    check(layers.state.weld.empty() && layers.state.neighbors[1].c == ~0u &&
          layers.state.neighbors[2].c == ~0u, "an intermediate vertex cannot bridge separate sheets");
}

std::vector<Mark> trickle(int fps, bool split) {
    Panel p;
    if (split) p.split();
    p.wound({0,.04f,0});
    check(has_flow(p.state) && p.marks.size() == 1 && p.marks[0].wound, "wound starts a stream");
    if (fps < 0) {
        for (int i = 0; i < 61; ++i) {
            p.step(.008f);
            p.step(.081f);
            p.step(.027f);
        }
    } else if (fps) {
        for (int i = 0; i < 7 * fps; ++i) p.step(1.0f / fps);
    } else {
        p.step(7);
    }
    check(!has_flow(p.state) && p.marks.size() > 5 && p.marks.back().at.tri == 1,
          "trickle traverses the diagonal edge and expires");
    for (size_t i = 1; i < p.marks.size(); ++i) {
        const Mark& m = p.marks[i];
        const Mark& prev = p.marks[i-1];
        float dy = prev.at.p.y - m.at.p.y;
        float dx = prev.at.p.x - m.at.p.x;
        check(!m.wound && near(m.at.p.z, 0) && dy >= -0.00001f && std::abs(dx) <= .4f*dy + .00001f &&
              std::sqrt(dx*dx + dy*dy) < 1.1f*prev.radius, "connected downward stroke remains on the surface");
    }
    return p.marks;
}

void variation(float radius) {
    Panel p;
    float shortest = 1, longest = 0, narrowest = 1, widest = 0, slowest = 1, fastest = 0;
    unsigned bent = 0, count = 0;
    for (int i = 0; i < 16; ++i) {
        p.marks.clear();
        p.wound({0,.32f,0}, radius);
        const Trickle& t = p.state.streams.front();
        float speed = t.speed, lifetime = t.lifetime;
        check(speed > 0 && speed <= .14f && lifetime > 0 && lifetime <= 6.5f, "bounded speed and lifetime");
        slowest = std::min(slowest, speed);
        fastest = std::max(fastest, speed);
        p.step(7);
        check(!has_flow(p.state) && p.marks.size() > 5 && p.marks.size() < 85, "bounded stamp count");
        count += unsigned(p.marks.size() - 1);
        V end = p.marks.back().at.p;
        float length = .32f - end.y;
        float width = p.marks[1].radius;
        check(std::abs(.5f * speed * lifetime - length) < width*1.1f, "observed drop matches drying rate");
        check(p.marks.back().radius < width * .8f, "stream narrows before drying");
        shortest = std::min(shortest, length);
        longest = std::max(longest, length);
        narrowest = std::min(narrowest, width);
        widest = std::max(widest, width);
        float deviation = 0, lastTurn = 0;
        bool haveTurn = false;
        V previous = p.marks.front().at.p;
        for (const Mark& mark : p.marks) {
            V spot = mark.at.p;
            float chord = end.x * (.32f - spot.y) / length;
            deviation = std::max(deviation, std::abs(chord - spot.x));
            float drop = previous.y - spot.y;
            if (drop > .00005f) {
                float turn = (spot.x - previous.x) / drop;
                check(!haveTurn || std::abs(turn - lastTurn) < .28f, "smooth changes of direction");
                lastTurn = turn;
                haveTurn = true;
            }
            previous = spot;
        }
        if (deviation > width * .7f) ++bent;
    }
    std::printf("  wound R%.0f mm: drop %.0f-%.0f mm, stroke R%.2f-%.2f mm, %.1f marks on average\n",
                1000*radius, 1000*shortest, 1000*longest, 1000*narrowest, 1000*widest, count/16.f);
    check(longest > 1.28f * shortest && widest > 1.16f * narrowest && fastest > 1.1f * slowest,
          "identical shots produce varied travel, thickness and speed");
    check(bent >= 12, "lateral movement bends the trail beyond a straight slant");
    if (radius < .018f) check(longest < .12f && widest < .0029f, "pellets leave smaller trails");
    if (radius >= .03f) check(longest > 2 * shortest && widest > 1.5f * narrowest,
                             "large wounds on one surface include both short and long trails");
}

void gravity() {
    auto reference = trickle(0, false);
    for (int fps : {-1, 25, 144}) {
        auto observed = trickle(fps, true);
        check(reference.size() == observed.size(), "fixed mark count at different frame rates");
        for (size_t i = 0; i < reference.size(); ++i) {
            check(near(reference[i].at.p, observed[i].at.p) && near(reference[i].radius, observed[i].radius),
                  "same path and width across frame intervals and UV seams");
        }
    }
    Panel p;
    p.wound({0,.16f,0});
    p.step(0);
    p.step(-1);
    check(p.marks.size() == 1 && p.state.streams[0].age == 0, "pause retains the starting point");
    p.step(.5f);
    V tip = p.marks.back().at.p;
    size_t before = p.marks.size();
    p.rotate(roll);
    p.step(.5f);
    check(p.marks.size() > before && near(p.marks[before].at.p.x, -tip.y, .006f) &&
          p.marks.back().at.p.y < tip.x - .015f,
          "front follows the pose while new blood follows world gravity");
    Panel slope;
    slope.wound({0,.08f,0});
    slope.rotate(tilt);
    slope.step(7);
    float previous = .04f;
    check(slope.marks.size() > 5, "a sloped surface supports movement");
    for (size_t i = 1; i < slope.marks.size(); ++i) {
        V q = slope.marks[i].at.p;
        check(q.y <= previous + .00001f && near(q.z, 1.7320508f*q.y), "downhill on a tilted surface");
        previous = q.y;
    }
    Panel level;
    level.wound({0,.08f,0});
    level.rotate(flat);
    level.step(.5f);
    check(level.marks.size() == 1, "no sliding on a horizontal face");
    level.rotate(flat);
    level.step(.5f);
    check(level.marks.size() > 1, "motion resumes after tilting");
    Panel gap;
    gap.split();
    gap.wound({0,.08f,0});
    for (unsigned i : {1u, 4u, 5u}) gap.v[i].p.z += .01f;
    gap.step(2);
    for (const Mark& m : gap.marks) check(m.at.tri == 0, "no jump across an opening seam");
    Panel detached;
    detached.split();
    for (unsigned i : {1u, 4u, 5u}) detached.v[i].p.z += .002f;
    detached.wound({0,.08f,0});
    detached.step(2);
    for (const Mark& m : detached.marks) check(m.at.tri == 0, "no jump to nearby clothing");
}
} // namespace

int main() {
    location();
    repeated_hits();
    micro_seams();
    gravity();
    for (float radius : {.008f, .011f, .017f, .03f, .038f, .055f}) variation(radius);
    std::puts("body mesh: contact, immutable positions and normals, seams and gravity passed");
    return 0;
}
