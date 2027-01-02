#include "body_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>

namespace wounds {
namespace {

using Pose = std::vector<Vertex>;
using Faces = std::vector<Tri>;
constexpr unsigned none = ~0u;
constexpr float seam = 0.0001f; // 0.1 mm, for copies of the same edge after skinning

V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(V a, V b) { return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x}; }
float length2(V a) { return dot(a, a); }
bool valid(V a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
V unit(V a, V fallback = {}) {
    float s = length2(a);
    return s > 1e-20f && std::isfinite(s) ? a * (1.0f / std::sqrt(s)) : fallback;
}
unsigned& corner(Tri& t, unsigned i) { return i == 0 ? t.a : i == 1 ? t.b : t.c; }
float weight(V a, unsigned i) { return i == 0 ? a.x : i == 1 ? a.y : a.z; }
V clamp_weights(V w) {
    w = {std::max(0.0f, w.x), std::max(0.0f, w.y), std::max(0.0f, w.z)};
    float sum = w.x + w.y + w.z;
    return sum > 0.0f ? w * (1.0f / sum) : V{1, 0, 0};
}
bool inside(V w, float eps = 0.00001f) {
    return w.x >= -eps && w.y >= -eps && w.z >= -eps &&
           std::abs(w.x + w.y + w.z - 1.0f) <= 0.001f;
}
bool indices(const Pose& v, Tri t) { return t.a < v.size() && t.b < v.size() && t.c < v.size(); }
V area_normal(const Pose& v, Tri t) {
    V n = cross(v[t.b].p - v[t.a].p, v[t.c].p - v[t.a].p);
    // Imported models need not use the same winding as our vector convention.
    return dot(n, v[t.a].n + v[t.b].n + v[t.c].n) < 0 ? n * -1 : n;
}

// Keep track of a material point by triangle and weights, never by its last
// world position. Compute weights from local differences to retain precision.
struct Face {
    V a, ab, ac, n, gradB, gradC;
    bool read(const Pose& v, Tri t) {
        if (!indices(v, t)) return false;
        a = v[t.a].p;
        ab = v[t.b].p - a;
        ac = v[t.c].p - a;
        V raw = cross(ab, ac);
        float s = length2(raw);
        if (!(s > 1e-18f) || !std::isfinite(s)) return false;
        gradB = cross(ac, raw) * (1.0f / s);
        gradC = cross(raw, ab) * (1.0f / s);
        float sign = dot(raw, v[t.a].n + v[t.b].n + v[t.c].n) < 0 ? -1.0f : 1.0f;
        n = raw * (sign / std::sqrt(s));
        return true;
    }
    V weights(V offset, float total = 1.0f) const {
        float b = dot(offset, gradB), c = dot(offset, gradC);
        return {total - b - c, b, c};
    }
    V position(V w) const { return a + ab * w.y + ac * w.z; }
    Contact contact(unsigned i, V w) const { return {i, w, position(w), n}; }
    V nearest(V offset) const {
        V w = weights(offset);
        if (inside(w)) return clamp_weights(w);
        const V p[3] = {{}, ab, ac};
        const V axis[3] = {{1,0,0}, {0,1,0}, {0,0,1}};
        float best = length2(offset);
        w = axis[0];
        for (int i = 0; i < 3; ++i) {
            int j = (i + 1) % 3;
            V edge = p[j] - p[i], from = offset - p[i];
            float t = std::clamp(dot(from, edge) / length2(edge), 0.0f, 1.0f);
            float d = length2(from - edge * t);
            if (d < best) {
                best = d;
                w = axis[i] * (1.0f - t) + axis[j] * t;
            }
        }
        return w;
    }
};

struct Edge {
    unsigned tri, opposite, a, b;
};

unsigned root(std::vector<unsigned>& parent, unsigned i) {
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

// Split edge copies can be separated by unrelated vertices in any one
// coordinate order. Index only open endpoints, keeping one representative
// per group. The cell is slightly wider than the search radius to absorb
// roundoff at cell boundaries. Each octant has diameter < seam, so at most
// eight representatives fit in one cell. The ordered index bounds the
// search at O(n log n) even with thousands of identical coordinates.
void seam_keys(const Pose& v, const std::vector<Edge>& edges, std::vector<unsigned>& keys) {
    using Cell = std::array<double, 3>;
    std::multimap<Cell, unsigned> grid;
    auto axis = [](float x) { return std::floor(x / (1.1 * seam)); };
    for (const Edge& e : edges) keys[e.a] = keys[e.b] = none;
    for (unsigned id = 0; id < keys.size(); ++id) {
        if (keys[id] != none) continue;
        keys[id] = id;
        V p = v[id].p;
        if (!valid(p)) continue;
        Cell cell{axis(p.x), axis(p.y), axis(p.z)};
        float best = seam * seam;
        // One lower_bound reads all three adjacent Z cells in order.
        for (int i = -1; i <= 1; ++i) for (int j = -1; j <= 1; ++j) {
            double x = cell[0]+i, y = cell[1]+j;
            auto it = grid.lower_bound({x,y,cell[2]-1});
            for (; it != grid.end(); ++it) {
                const Cell& c = it->first;
                if (c[0] != x || c[1] != y || c[2] > cell[2]+1) break;
                float d = length2(v[it->second].p - p);
                if (d < best || (d == best && it->second < keys[id])) {
                    keys[id] = it->second;
                    best = d;
                }
            }
        }
        if (keys[id] == id) grid.emplace(cell, id);
    }
}

// Connect actual shared edges first. Only two matching open edges with
// opposite traversal can be a split UV or normal seam. Coincident points
// alone (a hand touching a jacket, for example) do not connect two sheets.
void topology(MeshState& s, const Pose& v, const Faces& tris) {
    s.vertices = v.size();
    s.neighbors.assign(tris.size(), Tri{none, none, none});
    s.weld.resize(v.size());
    std::iota(s.weld.begin(), s.weld.end(), 0u);
    std::vector<Edge> edges;
    edges.reserve(3 * tris.size());
    for (unsigned i = 0; i < tris.size(); ++i) {
        Tri t = tris[i];
        if (!indices(v, t) || t.a == t.b || t.b == t.c || t.c == t.a) continue;
        edges.push_back({i, 0, t.b, t.c});
        edges.push_back({i, 1, t.c, t.a});
        edges.push_back({i, 2, t.a, t.b});
    }
    std::vector<unsigned> keys(v.size());
    std::iota(keys.begin(), keys.end(), 0u);
    bool joined = false;
    for (int pass = 0; pass < 2 && !edges.empty(); ++pass) {
        if (pass) seam_keys(v, edges, keys);
        auto key = [&](const Edge& e) {
            return std::minmax(keys[e.a], keys[e.b]);
        };
        std::sort(edges.begin(), edges.end(), [&](const Edge& a, const Edge& b) {
            return key(a) < key(b);
        });
        size_t open = 0;
        for (size_t i = 0, end; i < edges.size(); i = end) {
            Edge e = edges[i];
            for (end = i + 1; end < edges.size() && key(e) == key(edges[end]); ++end) {}
            if (end == i + 1) edges[open++] = e;
            if (end != i + 2) continue;
            Edge f = edges[i + 1];
            if (e.tri == f.tri) continue;
            if (pass) {
                if (keys[e.a] != keys[f.b] || keys[e.b] != keys[f.a] || keys[e.a] == keys[e.b]) continue;
                // Two points may be within tolerance of a third one but
                // too far from each other to form a seam.
                if (length2(v[e.a].p - v[f.b].p) > seam * seam ||
                    length2(v[e.b].p - v[f.a].p) > seam * seam) continue;
                Tri t = tris[e.tri], u = tris[f.tri];
                if (length2(v[corner(t,e.opposite)].p - v[corner(u,f.opposite)].p) <= seam * seam) continue;
                if (dot(unit(area_normal(v, t)), unit(area_normal(v, u))) < -0.9f) continue;
                s.weld[root(s.weld, e.a)] = root(s.weld, f.b);
                s.weld[root(s.weld, e.b)] = root(s.weld, f.a);
                joined = true;
            }
            corner(s.neighbors[e.tri], e.opposite) = f.tri;
            corner(s.neighbors[f.tri], f.opposite) = e.tri;
        }
        edges.resize(open);
    }
    if (joined) {
        for (unsigned i = 0; i < v.size(); ++i) s.weld[i] = root(s.weld, i);
    } else {
        s.weld.clear();
    }
}

unsigned group(const MeshState& s, unsigned i) { return s.weld.empty() ? i : s.weld[i]; }

bool same_mesh(const MeshState& s, const Pose& v, const Faces& tris) {
    return s.vertices == v.size() && s.neighbors.size() == tris.size() &&
           (s.weld.empty() || s.weld.size() == v.size());
}

// Stateless samples keyed by the wound and distance along its path. No
// frame-dependent noise or global random generator shared by actors.
unsigned mix(unsigned x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

float fraction(unsigned x) { return float(x & 65535u) / 65536.f; }

void profile(Trickle& t) {
    float phase = t.travelled * t.frequency;
    unsigned knot = unsigned(phase);
    float f = phase - knot;
    f = f*f*(3 - 2*f);
    unsigned a = mix(t.seed + knot), b = mix(t.seed + knot + 1);
    float bend = fraction(a) + f * (fraction(b) - fraction(a));
    float width = fraction(a >> 16) + f * (fraction(b >> 16) - fraction(a >> 16));
    t.turn = (bend - .5f) * .78f;
    float progress = std::min(1.f, 2 * t.travelled / (t.lifetime * t.speed));
    float taper = 1 - .43f * progress * progress;
    t.radius = std::clamp(t.baseRadius * taper * (.93f + .14f * width), .00075f, t.widthLimit);
}

Trickle start(const Contact& at, float radius, unsigned sequence, bool heavy) {
    Trickle t{};
    t.tri = at.tri;
    t.bary = at.bary;
    t.seed = mix(sequence ^ (at.tri * 0x9e3779b9u) ^
                 (unsigned(at.bary.x * 4096) << 16) ^ unsigned(at.bary.y * 4096));
    unsigned size = mix(t.seed - 1);
    // Narrow pellet trails already approach one texel. Allow a broader
    // range of widths and drying times for larger wounds on the same cloth.
    float scale = std::clamp((radius - .010f) / .020f, 0.f, 1.f);
    float spread = .37f + .20f * scale;
    t.baseRadius = std::clamp(radius * .13f, .0015f, .005f) * (1.17f - spread * fraction(size));
    if (heavy) {
        // A wider ribbon keeps one integration path even for a contact shot.
        float factor = 1.f + .68f * std::clamp((radius - .032f) / .037f, 0.f, 1.f);
        t.baseRadius *= factor;
        t.widthLimit *= factor;
    }
    t.speed = std::clamp(radius * 2.8f, .031f, .125f) * (.83f + .29f * fraction(size >> 16));
    float drying = .35f + .32f * scale;
    t.lifetime = (3.f + 3.5f * scale) * (1 - drying * (1 - fraction(t.seed)));
    // Keep thin streams short enough to use the same stamp budget as a
    // regular wound, including the narrower spacing near the drying tip.
    t.lifetime = std::min(t.lifetime, 116.f * t.baseRadius / t.speed);
    t.frequency = 1.f / (t.baseRadius * (5.f + 3.f * fraction(t.seed >> 16)));
    profile(t);
    return t;
}

} // namespace

bool locate(const Pose& pose, const Faces& tris, V point, V direction, Contact& out, float maxDistance, bool outside) {
    out = {};
    if (!valid(point) || !valid(direction) || !(maxDistance >= 0.0f) || !std::isfinite(maxDistance)) return false;
    V ray = unit(direction);
    float best = maxDistance * maxDistance;
    bool direct = false;
    for (unsigned i = 0; i < tris.size(); ++i) {
        Face f;
        if (!f.read(pose, tris[i])) continue;
        V relative = point - f.a;
        float facing = dot(f.n, ray);
        if (facing < -0.00001f) {
            float along = -dot(relative, f.n) / facing;
            V w = f.weights(relative + ray * along);
            // A blast is aimed at a joint inside the body. Prefer the
            // outermost incoming surface within the same bounded search.
            float cost = outside ? along : along * along;
            if (std::abs(along) <= maxDistance && (!direct || cost < best) && inside(w)) {
                best = cost;
                out = f.contact(i, clamp_weights(w));
                direct = true;
            }
        }
        // A bone estimate or a grazing shot can miss the triangle by a little.
        if (direct) continue;
        V w = f.nearest(relative);
        float d = length2(f.position(w) - point);
        if (d <= best) {
            best = d;
            out = f.contact(i, w);
        }
    }
    return out.tri != none;
}

bool follow_contact(const Pose& pose, const Faces& tris, Contact& at) {
    Face face;
    if (at.tri >= tris.size() || !face.read(pose, tris[at.tri])) return false;
    at = face.contact(at.tri, at.bary);
    return true;
}

bool hit(MeshState& s, const Pose& reference, const Faces& tris, const Contact& at,
         float radius, std::vector<Mark>& added, float bleedScale) {
    if (!std::isfinite(radius) || radius < 1e-6f || !inside(at.bary) ||
        !valid(at.p) || !valid(at.n) || at.tri >= tris.size() ||
        !indices(reference, tris[at.tri])) return false;
    if (!s.vertices) topology(s, reference, tris);
    if (!same_mesh(s, reference, tris)) return false;
    Contact spot = at;
    spot.bary = clamp_weights(at.bary);
    added.push_back({spot, radius, true});
    start_flow(s, added.back(), bleedScale);
    return true;
}

void start_flow(MeshState& s, const Mark& source, float bleedScale, bool heavy) {
    // Dry soot must not create a stream or evict an existing one. The
    // central fragment cut is much smaller than the surrounding blast.
    if (!(bleedScale > 0) || !source.faces.contains(source.at.tri)) return;
    if (s.streams.size() >= 24) s.streams.erase(s.streams.begin());
    s.streams.push_back(start(source.at, source.radius * bleedScale, ++s.sequence, heavy));
    s.streams.back().faces = source.faces;
    s.streams.back().effect = source.effect | Trail;
}

namespace {

// Project gravity onto the face and add a sideways tangent perpendicular
// to it. Its Y component is zero, so a bend can never carry a drop uphill.
V downhill(V n, float turn) {
    return {n.x*n.y + n.z*turn, -(n.x*n.x + n.z*n.z), n.z*n.y - n.x*turn};
}

// Convert edge weights by shared vertex identity, never by looking for the
// nearest world-space triangle. Split sections may part when a joint bends.
bool cross_edge(const MeshState& s, const Pose& v, Tri from, unsigned edge, V w, Tri to, V& dest) {
    float b[3] = {};
    for (unsigned k = 0; k < 3; ++k) {
        if (k == edge) continue;
        unsigned i = corner(from, k), j = 0;
        while (j < 3 && group(s, i) != group(s, corner(to, j))) ++j;
        if (j == 3 || length2(v[i].p - v[corner(to, j)].p) > seam * seam) return false;
        b[j] = weight(w, k);
    }
    dest = clamp_weights({b[0], b[1], b[2]});
    return true;
}

void advance(Trickle& stream, const MeshState& s, const Pose& v, const Faces& tris,
             float dt, std::vector<Mark>& added) {
    // Integrate linear drying. On a vertical face, the total drop along
    // gravity is speed * lifetime / 2 irrespective of the frame interval.
    dt = std::min(dt, stream.lifetime - stream.age);
    float remaining = stream.speed * dt * (1.0f - (stream.age + dt * 0.5f) / stream.lifetime);
    stream.age = std::min(stream.age + dt, stream.lifetime);
    Face face;
    if (stream.tri >= tris.size() || !face.read(v, tris[stream.tri])) return;
    // Limit traversal in case of tiny slivers or a non-manifold vertex.
    for (int step = 0; step < 384 && remaining > 1e-8f; ++step) {
        float spacing = stream.radius * 1.05f;
        V direction = downhill(face.n, stream.turn);
        float slope = std::sqrt(length2(direction));
        if (slope < 0.0001f) break;
        V rate = face.weights(direction, 0.0f);
        float travel = std::min(remaining, (spacing - stream.distance) / slope);
        unsigned edge = none;
        for (unsigned k = 0; k < 3; ++k) {
            float speed = weight(rate, k);
            if (speed >= -1e-6f) continue;
            float exit = -weight(stream.bary, k) / speed;
            if (exit <= travel) {
                travel = exit;
                edge = k;
            }
        }
        stream.bary = clamp_weights(stream.bary + rate * travel);
        remaining -= travel;
        stream.distance += travel * slope;
        if (stream.distance >= spacing - 1e-7f || (edge != none && stream.distance > 1e-6f)) {
            stream.travelled += stream.distance;
            profile(stream);
            added.push_back({face.contact(stream.tri, stream.bary), stream.radius, false, stream.faces, stream.effect});
            stream.distance = 0;
        }
        if (edge == none) continue;
        Tri neighbors = s.neighbors[stream.tri];
        unsigned next = corner(neighbors, edge);
        Face other;
        V dest;
        if (!stream.faces.contains(next) || next >= tris.size() || !other.read(v, tris[next]) ||
            !cross_edge(s, v, tris[stream.tri], edge, stream.bary, tris[next], dest)) break;
        // A crease with uphill faces on both sides traps the drop until the
        // pose changes. Do not bounce between those faces or bridge the gap.
        V nextRate = other.weights(downhill(other.n, stream.turn), 0.0f);
        Tri back = s.neighbors[next];
        unsigned entry = back.a == stream.tri ? 0 : back.b == stream.tri ? 1 : 2;
        if (weight(nextRate, entry) <= 1e-6f) break;
        stream.bary = dest;
        stream.tri = next;
        face = other;
        added.push_back({face.contact(next, dest), stream.radius, false, stream.faces, stream.effect});
        stream.distance = 0;
    }
}

} // namespace

void flow(MeshState& s, const Pose& pose, const Faces& tris, float dt, std::vector<Mark>& added) {
    if (!(dt > 0) || !std::isfinite(dt) || !same_mesh(s, pose, tris)) return;
    for (Trickle& stream : s.streams) advance(stream, s, pose, tris, dt, added);
    s.streams.erase(std::remove_if(s.streams.begin(), s.streams.end(),
        [](const Trickle& t) { return t.age >= t.lifetime; }), s.streams.end());
}

} // namespace wounds
