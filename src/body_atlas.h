#ifndef MAXDYNAMICS_BODY_ATLAS_H
#define MAXDYNAMICS_BODY_ATLAS_H

#include "body_mesh.h"
#include "body_render.h"
#include "body_skin.h"
#include <cstddef>

namespace wounds {

// A single clipped polygon emits 3..15 consecutive vertices. Faces
// are numbered 0..65535. Keep the GPU vertex layout unchanged.
struct StampGroup {
    unsigned short face;
    unsigned char vertices : 7;
    unsigned char soaked : 1;
    unsigned char effect;
    unsigned char opacity = 255;
    unsigned char first = 0; // first clipped polygon of one complete brush projection
};

// Each range is one projection with a single material and source tag.
// The worker clips it once. The device thread advances only its opacity.
struct Fade {
    unsigned begin, end;
    float elapsed, duration;
};

struct Atlas {
    static constexpr std::size_t budget = 1024 * 1024 / sizeof(StampVertex);
    static constexpr std::size_t secondaryBudget = budget * 3 / 4;
    std::vector<StampVertex> stamps; // ordered replay for a lost target
    std::vector<StampGroup> groups;
    std::vector<unsigned> faces;     // source triangles touched so far
    std::vector<Fade> fades;
    std::vector<unsigned> dirty;
    std::vector<unsigned char> changed;
    void clean() {
        for (auto face : dirty) changed[face] = 0;
        dirty.clear();
    }
    unsigned skipped = 0;
    std::size_t prior = 0;          // stamp vertices already retained by the caller
    // A worker can stage whole impacts independently of retained history.
    // Its owner must make room before appending. Trails never evict a hole.
    bool rolling = false;
    bool fixedOpacity = false;     // permanent translucency, independent of fades
    std::size_t limit(bool primary) const {
        if (primary && rolling) return budget;
        const auto cap = primary ? budget : secondaryBudget;
        return prior < cap ? cap - prior : 0;
    }
};

void fade_in(Atlas& atlas, std::size_t begin, float elapsed, float duration);
void advance_fades(Atlas& atlas, float dt);
void append_stamps(Atlas& atlas, const Atlas& delta);
// Evict complete old projections only. Rebuild the per-face tags if changed.
bool make_room(Atlas& atlas, std::size_t incoming, std::vector<unsigned char>& tags);

struct Removal {
    unsigned wounds = 0, trails = 0;
    bool soaking = false;
    bool matches(unsigned tags, bool soaked = false) const {
        return (soaking && soaked) || (tags & (tags & Trail ? trails : wounds)) != 0;
    }
};

// Compact the replay without changing the order of the surviving stamps.
// Return the union of surviving source tags per face.
void prune(Atlas& atlas, Removal remove, std::vector<unsigned char>& tags);

// One continuous projection on a masked subset of the original faces.
// Per-vertex x/y are signed offsets from the brush centre, in radii.
void stamp_projection(Atlas& atlas, const std::vector<Tri>& masked,
                      const std::vector<V>& uv, unsigned variant, unsigned char effect,
                      unsigned char opacity = 255);

// Project one brush onto the connected sheet, using this frame's pose.
// Both a bruise and its runoff stay within the original material.
void stamp(Atlas& atlas, const MeshState& mesh, const std::vector<Vertex>& pose,
           const std::vector<Tri>& tris, const Mark& mark, unsigned variant);

// Emit just the affected triangles, in the space of the supplied vertices.
void layer(const Atlas& atlas, const std::vector<Vertex>& pose,
           const std::vector<Tri>& tris, std::vector<LayerVertex>& out,
           unsigned firstFace = 0, unsigned totalFaces = 0);

// Draw a skinned section using positions only, once per painted vertex.
void layer(const Atlas& atlas, const Skin& skin, const std::vector<Matrix>& bones,
           std::vector<LayerVertex>& out, unsigned firstFace, unsigned totalFaces);

} // namespace wounds
#endif
