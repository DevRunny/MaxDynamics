#ifndef MAXDYNAMICS_BODY_MESH_H
#define MAXDYNAMICS_BODY_MESH_H

#include <cstddef>
#include <vector>

namespace wounds {

struct V { float x, y, z; };
struct Vertex { V p, n; };
struct Tri { unsigned a, b, c; };

struct Contact {
    unsigned tri = ~0u;
    V bary{}; // weights of a, b and c. Stable when the pose changes.
    V p{}, n{}; // position and outward normal in the sampled pose
};

// Melee strokes must stay on the same skin material even at welded seams.
struct FaceRange {
    unsigned first = 0, end = ~0u;
    bool contains(unsigned tri) const { return first <= tri && tri < end; }
};

// Trails carry the source bit as well. A menu change can remove either
// the whole wound or just its runoff, even after the drop has dried.
enum Effect : unsigned char {
    Bullet = 1, Pellet = 2, Burn = 4, Blast = 8, Pipe = 16, Bat = 32,
    Bruise = Pipe | Bat, Head = 64, Trail = 128
};

struct Mark {
    Contact at;
    float radius;
    bool wound; // false for a stroke along a trickle
    FaceRange faces{};
    unsigned char effect = Bullet;
};

struct Trickle {
    unsigned tri;
    V bary;
    float age, radius, speed, distance; // distance since the last mark
    float lifetime, baseRadius, travelled, turn, frequency;
    unsigned seed;
    FaceRange faces{};
    unsigned char effect = 0;
    float widthLimit = .006f;
};

// One instance per actor and mesh topology. A new topology needs a new state.
struct MeshState {
    std::size_t vertices = 0;
    std::vector<unsigned> weld; // coincident edge vertices, empty if none
    std::vector<Tri> neighbors; // across the edge opposite a, b, c
    std::vector<Trickle> streams;
    unsigned sequence = 0; // keep repeated hits distinct even after streams dry
};

inline bool has_flow(const MeshState& state) { return !state.streams.empty(); }

// All poses are fresh, skinned vertices in level space, in metres.
// point is an estimated impact, direction points along the shot.
bool locate(const std::vector<Vertex>& pose, const std::vector<Tri>& tris,
            V point, V direction, Contact& out, float maxDistance = 0.30f, bool outside = false);
bool follow_contact(const std::vector<Vertex>& pose, const std::vector<Tri>& tris, Contact& at);

// Use the bind pose on the first hit to identify seams. Later hits only
// need matching vertex counts. The contact always comes from the live pose.
bool hit(MeshState& state, const std::vector<Vertex>& reference, const std::vector<Tri>& tris,
         const Contact& at, float radius, std::vector<Mark>& added, float bleedScale = 1);
void start_flow(MeshState& state, const Mark& source, float bleedScale, bool heavy = false);
void flow(MeshState& state, const std::vector<Vertex>& pose, const std::vector<Tri>& tris,
          float dt, std::vector<Mark>& added);

} // namespace wounds
#endif
