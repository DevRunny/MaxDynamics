#include "step_floor.h"
#include "ragdoll.h"
extern "C" {
#include "game.h"
}
#include <algorithm>
#include <cmath>

namespace wounds {
namespace {
constexpr unsigned maxScans = 2;
constexpr int capacity = 1024;
constexpr float halfWidth = .058f, halfLength = .145f;
constexpr float heightError = .17f;
constexpr float uneven = .018f;

V read(const float* p) { return {p[0],p[1],p[2]}; }
V sub(V a, V b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
V scale(V a, float f) { return {a.x*f,a.y*f,a.z*f}; }
V cross(V a, V b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
float lengthSq(V a) { return a.x*a.x + a.y*a.y + a.z*a.z; }
V unit(V a) { return scale(a,1.f/std::sqrt(lengthSq(a))); }

// Keep the full sole on one surface. Small seams in the level mesh are
// common, but a stair, a hole or a second floor cannot support a print.
template<class Supported>
bool on_plane(V sole, V facing, V n, V& center, V& normal, V& right, V& forward, Supported supports) {
    facing.y = -(facing.x*n.x + facing.z*n.z) / n.y;
    V f = unit(facing), r = cross(n,f);
    for (int row = -2; row <= 2; ++row) {
        for (int col = -1; col <= 1; ++col) {
            float along = row * (.5f*halfLength), across = col * halfWidth;
            V at{sole.x + along*f.x + across*r.x, sole.y + along*f.y + across*r.y,
                 sole.z + along*f.z + across*r.z};
            if (!supports(at)) return false;
        }
    }
    center = sole;
    normal = n;
    forward = f;
    right = r;
    return true;
}

int physics_floor(V at, float above, float below, V& point, V& normal) {
    float from[] = {at.x,at.y+above,at.z}, p[3], n[3];
    int status = ragdoll_step_floor(from,above+below,p,n);
    if (status == 1) {
        point = read(p);
        normal = read(n);
    }
    return status;
}
}

bool StepFloor::Face::height(V at, float& y) const {
    V d = sub(at, a);
    float u = (d.z*ac.x - d.x*ac.z)*inverse;
    float v = (ab.z*d.x - ab.x*d.z)*inverse;
    // Include shared edges even when the sole lies on a room diagonal.
    if (u < -.00001f || v < -.00001f || u+v > 1.00001f) return false;
    y = a.y + ab.y*u + ac.y*v;
    return true;
}

bool StepFloor::Tile::place(V sole, V facing, V& center, V& normal, V& right, V& forward) const {
    const Face* best = nullptr;
    float error = heightError, level = 0;
    for (const auto& face : faces) {
        float y;
        if (face.height(sole,y) && std::abs(y-sole.y) <= error) {
            best = &face;
            error = std::abs(y-sole.y);
            level = y;
        }
    }
    if (!best) return false;
    sole.y = level;
    return on_plane(sole,facing,best->up,center,normal,right,forward,[&](V at) {
        bool supported = false;
        for (const auto& face : faces) {
            float y;
            if (!face.height(at,y)) continue;
            float gap = y - at.y;
            if (gap > uneven && gap < .25f) return false;
            if (std::abs(gap) <= uneven) supported = true;
        }
        return supported;
    });
}

void StepFloor::begin_frame() {
    ++frame;
    scans = 0;
}

void StepFloor::clear() {
    for (auto& tile : tiles) tile = {};
    frame = 1;
    scans = 0;
}

bool StepFloor::project(V sole, V facing, V& center, V& normal, V& right, V& forward) {
    if (!std::isfinite(lengthSq(sole)) || !std::isfinite(lengthSq(facing)) ||
        facing.x*facing.x + facing.z*facing.z < 1.e-8f)
        return false;
    // Physics and blood pools use the same persistent level triangles.
    // A cached render tile must not override a lift or bridge a ledge.
    V anchor, supportNormal;
    int hit = physics_floor(sole,heightError,heightError,anchor,supportNormal);
    if (hit < 0) return false;
    if (hit) {
        return on_plane(anchor,facing,supportNormal,center,normal,right,forward,[](V at) {
            V p, n;
            return physics_floor(at,.25f,uneven,p,n) == 1 && std::abs(p.y-at.y) <= uneven;
        });
    }
    Tile* oldest = tiles;
    bool fresh = false;
    for (auto& tile : tiles) {
        if (tile.used < oldest->used) oldest = &tile;
        V d = sub(sole,tile.origin);
        if (tile.faces.empty() || std::abs(d.y) > .6f ||
            std::max(std::abs(d.x),std::abs(d.z)) > tile.span)
            continue;
        if (tile.place(sole,facing,center,normal,right,forward)) {
            tile.used = frame;
            return true;
        }
        fresh |= tile.loaded == frame;
    }
    // The renderer can attach a previously hidden room later. Retry an
    // unsupported area on a later frame, without expiring valid floors.
    if (fresh || scans == maxScans) return false;
    static float raw[capacity*9];
    float position[] = {sole.x,sole.y,sole.z};
    float radius = 1.8f;
    ++scans;
    int count = game_cover_triangles(position,radius,raw,capacity);
    if (count >= capacity && scans < maxScans) {
        // A detailed room can fill the buffer before its floor is visited.
        radius = .4f;
        ++scans;
        count = game_cover_triangles(position,radius,raw,capacity);
    }
    if (count <= 0 || count >= capacity) return false;
    Tile& tile = *oldest;
    tile.faces.clear();
    tile.origin = sole;
    tile.span = radius - .17f;
    tile.loaded = tile.used = frame;
    for (int i = 0; i < count; ++i) {
        const float* t = raw + i*9;
        V a = read(t), b = read(t+3), c = read(t+6);
        if (std::min({a.y,b.y,c.y}) > sole.y+1.2f || std::max({a.y,b.y,c.y}) < sole.y-1.f)
            continue;
        V ab = sub(b,a), ac = sub(c,a);
        V n = cross(ab,ac);
        float len = lengthSq(n);
        if (!(n.y > 0 && len > 1.e-10f && std::isfinite(len))) continue;
        V up = scale(n,1.f/std::sqrt(len));
        if (up.y >= .60f) tile.faces.push_back({a,ab,ac,up,1.f/n.y});
    }
    return tile.place(sole,facing,center,normal,right,forward);
}
} // namespace wounds
