#include "body_atlas.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wounds {
namespace {

struct UV { float u, v; };
UV operator+(UV a, UV b) { return {a.u + b.u, a.v + b.v}; }
UV operator-(UV a, UV b) { return {a.u - b.u, a.v - b.v}; }
UV operator*(UV a, float s) { return {a.u * s, a.v * s}; }
float area(UV a, UV b) { return a.u * b.v - a.v * b.u; }
V operator-(V a, V b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
V operator*(V a, float s) { return {a.x*s, a.y*s, a.z*s}; }
float dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
V cross(V a, V b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
float length2(V a) { return dot(a, a); }
V unit(V a) { return a * (1.f / std::sqrt(length2(a))); }
unsigned corner(Tri t, unsigned i) { return i == 0 ? t.a : i == 1 ? t.b : t.c; }
bool valid(Tri t, size_t count) {
    // Masked faces keep their indices for replay, but block unfolding.
    return t.a != t.b && t.a != t.c && t.b != t.c && t.a < count && t.b < count && t.c < count;
}

// Material UVs can be mirrored or shared by different parts of a model.
// Each original triangle has its own fixed right triangle in our layer.
// The three barycentric weights map directly to its three corners.
struct Grid {
    unsigned columns;
    float cell, pad, span, bleed;

    explicit Grid(size_t count) {
        columns = unsigned(std::ceil(std::sqrt(double(count))));
        cell = 1.f / columns;
        pad = std::min(cell * .15f, 3.5f / (count < 512 ? 512.f : 1024.f));
        span = cell - 2 * pad;
        bleed = pad / (3.5f * span);
    }

    UV origin(unsigned tri) const {
        return {cell * (tri % columns) + pad, cell * (tri / columns) + pad};
    }
};

struct Patch {
    unsigned tri;
    UV p[3]; // corners of this face in brush pixels
};

// Clip in brush space, carrying destination atlas coordinates along. This
// keeps a narrow stroke on a wide triangle from sampling an adjacent brush.
int clip(const StampVertex* in, int n, StampVertex* out, bool vertical, float edge, bool keepAbove) {
    if (!n) return 0;
    auto distance = [&](StampVertex p) {
        float delta = (vertical ? p.v : p.u) - edge;
        return keepAbove ? delta : -delta;
    };
    int count = 0;
    auto a = in[n - 1];
    float da = distance(a);
    for (int i = 0; i < n; ++i) {
        auto b = in[i];
        float db = distance(b);
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
            float t = da / (da - db);
            out[count++] = {a.x + (b.x-a.x)*t, a.y + (b.y-a.y)*t,
                            a.u + (b.u-a.u)*t, a.v + (b.v-a.v)*t};
        }
        if (db >= 0) out[count++] = b;
        a = b;
        da = db;
    }
    return count;
}

bool project(Atlas& atlas, const Patch& face, const BrushRegion& brush, const Grid& g) {
    UV origin = g.origin(face.tri);
    auto map = [&](float b, float c) {
        UV uv = face.p[0] + (face.p[1] - face.p[0]) * b + (face.p[2] - face.p[0]) * c;
        return StampVertex{origin.u + b * g.span, origin.v + c * g.span, uv.u, uv.v};
    };
    // Cover an extra texel outside all three edges. Only the unexpanded
    // interior is sampled by layer(), so filtering across a seam stays solid.
    float d = g.bleed;
    StampVertex a[8] = {map(-d,-d), map(1+3*d,-d), map(-d,1+3*d)}, b[8];
    int n = clip(a, 3, b, false, brush.left, true);
    n = clip(b, n, a, false, brush.right, false);
    n = clip(a, n, b, true, brush.top, true);
    n = clip(b, n, a, true, brush.bottom, false);
    if (n < 3) return false;
    for (int i = 0; i < n; ++i) {
        // Keep clip interpolation roundoff inside the filter guard.
        a[i].u = std::clamp(a[i].u, brush.left, brush.right) / brushWidth;
        a[i].v = std::clamp(a[i].v, brush.top, brush.bottom) / brushHeight;
    }
    for (int i = 2; i < n; ++i) {
        atlas.stamps.push_back(a[0]);
        atlas.stamps.push_back(a[i-1]);
        atlas.stamps.push_back(a[i]);
    }
    if (std::find(atlas.faces.begin(), atlas.faces.end(), face.tri) == atlas.faces.end())
        atlas.faces.push_back(face.tri);
    return true;
}

// Unfold the next triangle about its shared edge. A world-space planar
// projection would stretch the stain around a sharp elbow. Never project
// through space onto a different garment or a hand in front of the wound.
bool unfold(const MeshState& mesh, const std::vector<Vertex>& pose, Tri t, Tri next, float alongScale,
            const Patch& from, unsigned edge, Patch& to) {
    unsigned a = (edge + 1) % 3, b = (edge + 2) % 3;
    auto match = [&](unsigned i) {
        auto group = [&](unsigned v) { return mesh.weld.empty() ? v : mesh.weld[v]; };
        for (unsigned k = 0; k < 3; ++k) {
            unsigned j = corner(next, k);
            if (group(i) == group(j) && length2(pose[i].p - pose[j].p) <= 1e-8f)
                return k;
        }
        return 3u;
    };
    unsigned u = match(corner(t, a)), v = match(corner(t, b));
    if (u == 3 || v == 3 || u == v) return false;
    unsigned w = 3 - u - v;
    V origin = pose[corner(next, u)].p;
    V axis = pose[corner(next, v)].p - origin, point = pose[corner(next, w)].p - origin;
    float span = length2(axis);
    if (!(span > 1e-16f)) return false;
    float along = dot(axis, point) / span;
    float height = std::sqrt(length2(cross(axis, point))) / span;
    if (!(height > 0) || !std::isfinite(height) || !std::isfinite(along)) return false;
    to.p[u] = from.p[a];
    to.p[v] = from.p[b];
    UV e = from.p[b] - from.p[a];
    if (area(e, from.p[edge] - from.p[a]) > 0) height = -height;
    // Form the perpendicular in metres, then reapply the brush's aspect.
    to.p[w] = to.p[u] + e * along + UV{-e.v / alongScale, e.u * alongScale} * height;
    return true;
}

} // namespace

void stamp_projection(Atlas& atlas, const std::vector<Tri>& masked,
                      const std::vector<V>& uv, unsigned variant, unsigned char effect, unsigned char opacity) {
    if (!opacity || variant >= brushCount || masked.empty() || masked.size() > 65536) return;
    const auto& brush = brushRegions[variant];
    const Grid grid(masked.size());
    const auto limit = atlas.limit(true);
    const size_t before = atlas.stamps.size(), facesBefore = atlas.faces.size(), groupsBefore = atlas.groups.size();
    for (unsigned i = 0; i < masked.size(); ++i) {
        Tri tri = masked[i];
        if (!valid(tri,uv.size())) continue;
        if (atlas.stamps.size() + 15 > limit) {
            atlas.stamps.resize(before);
            atlas.faces.resize(facesBefore);
            atlas.groups.resize(groupsBefore);
            ++atlas.skipped;
            return;
        }
        Patch face{i};
        for (unsigned j = 0; j < 3; ++j) {
            auto p = uv[corner(tri,j)];
            face.p[j] = {brush.x + p.x*brush.radius, brush.y + p.y*brush.radius};
        }
        size_t begin = atlas.stamps.size();
        if (!project(atlas,face,brush,grid)) continue;
        atlas.groups.push_back({static_cast<unsigned short>(i),
                                static_cast<unsigned char>(atlas.stamps.size()-begin),false,effect,opacity});
    }
    if (atlas.groups.size() != groupsBefore) {
        atlas.groups[groupsBefore].first = 1;
        if (opacity < 255) atlas.fixedOpacity = true;
    }
}

void stamp(Atlas& atlas, const MeshState& mesh, const std::vector<Vertex>& pose,
           const std::vector<Tri>& tris, const Mark& mark, unsigned variant) {
    unsigned start = mark.at.tri;
    if (!mark.faces.contains(start) || start >= tris.size() || !valid(tris[start], pose.size()) ||
        (!mesh.weld.empty() && mesh.weld.size() != pose.size()) ||
        !(mark.radius > 1e-6f) || !std::isfinite(mark.radius)) return;
    unsigned wound = variant >= pelletMid && variant < brushCount ? variant : variant % 3;
    const auto& brush = brushRegions[mark.wound ? wound : 3];
    Grid grid(tris.size());
    Tri t = tris[start];
    V a = pose[t.a].p, ab = pose[t.b].p - a, ac = pose[t.c].p - a;
    V normal = cross(ab, ac);
    if (!(length2(normal) > 1e-18f)) return;
    normal = unit(normal);
    if (dot(normal, mark.at.n) < 0) normal = normal * -1;
    V up = std::abs(normal.y) > .999f ? V{0,0,1} : V{0,1,0};
    V right = unit(cross(up, normal)), down = cross(right, normal) * brush.along;
    const bool soaked = mark.wound && wound == soakBrush;
    if (soaked) {
        // Tie the weave to an edge of the hit triangle, even after a roll
        // onto the floor. Adjacent triangles give the edge a different tilt.
        right = unit(ab);
        down = cross(right, normal);
    }
    float radius = mark.radius;
    if (!mark.wound) {
        // Keep a subpixel trickle visible without widening it beyond twice
        // the intended radius on extremely coarse models.
        float metres = std::sqrt(std::max(length2(ab), length2(ac)));
        float pixels = grid.span * (tris.size() < 512 ? 512.f : 1024.f);
        radius = std::clamp(.85f * metres / pixels, radius, 2 * radius);
    }
    Patch first{start};
    for (unsigned k = 0; k < 3; ++k) {
        V relative = pose[corner(t, k)].p - mark.at.p;
        first.p[k] = UV{brush.x, brush.y} + UV{dot(relative, right), dot(relative, down)} * (brush.radius / radius);
        if (!std::isfinite(first.p[k].u) || !std::isfinite(first.p[k].v)) return;
    }
    // Limit replay storage to 1 MiB per injured surface. Leave the final
    // quarter for bullet holes if many streams have already crossed it.
    const size_t limit = atlas.limit(mark.wound && !soaked);
    size_t before = atlas.stamps.size(), facesBefore = atlas.faces.size(), groupsBefore = atlas.groups.size();
    if (before + 15 > limit) {
        ++atlas.skipped;
        return;
    }
    std::vector<unsigned char> seen(tris.size());
    std::vector<Patch> queue{first};
    seen[start] = 1;
    for (size_t i = 0; i < queue.size(); ++i) {
        Patch face = queue[i];
        if (atlas.stamps.size() + 15 > limit) {
            atlas.stamps.resize(before);
            atlas.faces.resize(facesBefore);
            atlas.groups.resize(groupsBefore);
            ++atlas.skipped;
            return;
        }
        size_t begin = atlas.stamps.size();
        if (!project(atlas, face, brush, grid)) continue;
        atlas.groups.push_back({static_cast<unsigned short>(face.tri),
                                static_cast<unsigned char>(atlas.stamps.size() - begin), soaked, mark.effect,
                                255, static_cast<unsigned char>(atlas.groups.size() == groupsBefore)});
        if (face.tri >= mesh.neighbors.size()) continue;
        for (unsigned k = 0; k < 3; ++k) {
            unsigned next = corner(mesh.neighbors[face.tri], k);
            if (!mark.faces.contains(next)) continue;
            if (next >= tris.size() || seen[next] || !valid(tris[next], pose.size())) continue;
            UV u = face.p[(k+1)%3], v = face.p[(k+2)%3];
            if (std::min(u.u,v.u) > brush.right || std::max(u.u,v.u) < brush.left ||
                std::min(u.v,v.v) > brush.bottom || std::max(u.v,v.v) < brush.top) continue;
            Patch other{next};
            if (unfold(mesh, pose, tris[face.tri], tris[next], brush.along, face, k, other)) {
                seen[next] = 1;
                queue.push_back(other);
            }
        }
    }
}

static unsigned char coverage(float elapsed, float duration) {
    float x = std::clamp(elapsed / duration, 0.f, 1.f);
    return static_cast<unsigned char>(255.f * x*x * (3.f - 2.f*x) + .5f);
}

void fade_in(Atlas& atlas, size_t begin, float elapsed, float duration) {
    unsigned end = unsigned(atlas.groups.size());
    if (begin >= end || !(elapsed < duration) || !(duration > 0)) return;
    atlas.fades.push_back({unsigned(begin), end, elapsed, duration});
    auto alpha = coverage(elapsed, duration);
    for (size_t i = begin; i < end; ++i) atlas.groups[i].opacity = alpha;
}

void advance_fades(Atlas& atlas, float dt) {
    if (atlas.fades.empty() || !(dt > 0) || !std::isfinite(dt)) return;
    auto done = [&](Fade& f) {
        f.elapsed += dt;
        auto alpha = coverage(f.elapsed, f.duration);
        if (atlas.groups[f.begin].opacity != alpha) {
            for (unsigned i = f.begin; i < f.end; ++i) {
                auto& g = atlas.groups[i];
                g.opacity = alpha;
                if (g.face >= atlas.changed.size()) atlas.changed.resize(g.face+1);
                if (!atlas.changed[g.face]) {
                    atlas.dirty.push_back(g.face);
                    atlas.changed[g.face] = 1;
                }
            }
        }
        return alpha == 255;
    };
    atlas.fades.erase(std::remove_if(atlas.fades.begin(), atlas.fades.end(), done), atlas.fades.end());
}

void append_stamps(Atlas& atlas, const Atlas& delta) {
    atlas.fixedOpacity |= delta.fixedOpacity;
    unsigned base = unsigned(atlas.groups.size());
    for (Fade f : delta.fades) {
        f.begin += base;
        f.end += base;
        atlas.fades.push_back(f);
    }
    atlas.groups.insert(atlas.groups.end(), delta.groups.begin(), delta.groups.end());
    atlas.stamps.insert(atlas.stamps.end(), delta.stamps.begin(), delta.stamps.end());
    atlas.faces.insert(atlas.faces.end(), delta.faces.begin(), delta.faces.end());
}

template<class Drop>
static void compact(Atlas& atlas, std::vector<unsigned char>& tags, Drop drop) {
    std::fill(tags.begin(), tags.end(), static_cast<unsigned char>(0));
    atlas.faces.clear();
    size_t read = 0, write = 0, kept = 0;
    size_t fade = 0, live = 0;
    for (size_t index = 0; index < atlas.groups.size(); ++index) {
        auto group = atlas.groups[index];
        const bool erase = drop(index,group);
        if (fade < atlas.fades.size() && atlas.fades[fade].begin == index) {
            auto f = atlas.fades[fade++];
            if (!erase) {
                f.end -= unsigned(index-kept);
                f.begin = unsigned(kept);
                atlas.fades[live++] = f;
            }
        }
        if (!erase) {
            if (read != write)
                std::memmove(atlas.stamps.data() + write, atlas.stamps.data() + read,
                             group.vertices * sizeof(StampVertex));
            if (!tags[group.face]) atlas.faces.push_back(group.face);
            tags[group.face] |= group.effect;
            atlas.groups[kept++] = group;
            write += group.vertices;
        }
        read += group.vertices;
    }
    atlas.fades.resize(live);
    atlas.groups.resize(kept);
    atlas.stamps.resize(write);
}

void prune(Atlas& atlas, Removal remove, std::vector<unsigned char>& tags) {
    compact(atlas,tags,[&](size_t, StampGroup group) {
        return remove.matches(group.effect, group.soaked);
    });
}

bool make_room(Atlas& atlas, size_t incoming, std::vector<unsigned char>& tags) {
    const size_t total = atlas.stamps.size() + incoming;
    // Reclaim in batches to avoid invalidating the GPU target every frame.
    // Keep room for recent blood flow until the holes themselves fill it.
    constexpr size_t soft = Atlas::secondaryBudget - 512;
    if (!incoming || total < soft || (atlas.stamps.size() >= soft && total <= Atlas::budget))
        return false;
    auto rank = [](StampGroup g) {
        return g.effect & Trail ? 0u : g.soaked ? 1u : g.effect == (Burn | Head) ? 3u : 2u;
    };
    size_t ends[4]{}, freed = 0;
    for (unsigned tier = 0; tier != 4; ++tier) {
        if (tier && total - freed <= Atlas::budget) break;
        const size_t goal = Atlas::budget * (tier ? 7 : 5) / 8;
        for (size_t i = 0; i < atlas.groups.size() && total - freed > goal;) {
            const bool drop = rank(atlas.groups[i]) == tier;
            // A brush can cross many faces. Never split the projection,
            // including the groups of an in-progress opacity change.
            do {
                if (drop) freed += atlas.groups[i].vertices;
                ++i;
            } while (i < atlas.groups.size() && !atlas.groups[i].first);
            if (drop) ends[tier] = i;
        }
    }
    if (!freed) return false;
    atlas.clean();
    compact(atlas,tags,[&](size_t i,StampGroup g) { return i < ends[rank(g)]; });
    return true;
}

namespace {

template<typename Position>
void emit_layer(const Atlas& atlas, size_t vertices, const std::vector<Tri>& tris,
                std::vector<LayerVertex>& out, unsigned firstFace, unsigned totalFaces,
                Position position) {
    out.clear();
    if (tris.empty() || atlas.faces.empty()) return;
    Grid grid(totalFaces ? totalFaces : tris.size());
    out.reserve(3 * std::min(atlas.faces.size(), tris.size()));
    for (unsigned face : atlas.faces) {
        unsigned i = face - firstFace;
        if (i >= tris.size() || !valid(tris[i], vertices)) continue;
        UV a = grid.origin(face);
        for (unsigned k = 0; k < 3; ++k) {
            V point;
            if (!position(corner(tris[i], k), point)) {
                out.clear();
                return;
            }
            out.push_back({point.x, point.y, point.z,
                           a.u + (k == 1 ? grid.span : 0), a.v + (k == 2 ? grid.span : 0)});
        }
    }
}

} // namespace

void layer(const Atlas& atlas, const std::vector<Vertex>& pose,
           const std::vector<Tri>& tris, std::vector<LayerVertex>& out,
           unsigned firstFace, unsigned totalFaces) {
    emit_layer(atlas, pose.size(), tris, out, firstFace, totalFaces, [&](unsigned i, V& p) {
        p = pose[i].p;
        return true;
    });
}

void layer(const Atlas& atlas, const Skin& skin, const std::vector<Matrix>& bones,
           std::vector<LayerVertex>& out, unsigned firstFace, unsigned totalFaces) {
    if (atlas.faces.empty() || skin.tris.empty() || skin.bind.size() != skin.influences.size() ||
        !skin.count || skin.count > 7 || bones.empty()) {
        out.clear();
        return;
    }

    // A vertex shared by several cells has distinct UVs but one position.
    // Tag the scratch entries per section draw, avoiding a full mesh clear.
    struct Entry { V point; unsigned draw; };
    static thread_local std::vector<Entry> cache;
    static thread_local unsigned draw;
    if (cache.size() < skin.bind.size()) cache.resize(skin.bind.size());
    if (++draw == 0) {
        for (auto& entry : cache) entry.draw = 0;
        ++draw;
    }
    Entry* slots = cache.data();
    const unsigned tag = draw;
    emit_layer(atlas, skin.bind.size(), skin.tris, out, firstFace, totalFaces, [&](unsigned i, V& p) {
        Entry& slot = slots[i];
        if (slot.draw != tag) {
            V sum{};
            for (unsigned k = 0; k < skin.count; ++k) {
                Influence f = skin.influences[i][k];
                if (f.index >= bones.size()) return false;
                bones[f.index].add_point(skin.bind[i].p, f.weight, sum);
            }
            if (!(std::abs(sum.x) < 1e5f && std::abs(sum.y) < 1e5f && std::abs(sum.z) < 1e5f))
                return false;
            slot = {sum, tag};
        }
        p = slot.point;
        return true;
    });
}

} // namespace wounds
