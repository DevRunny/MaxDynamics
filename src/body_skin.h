#ifndef MAXDYNAMICS_BODY_SKIN_H
#define MAXDYNAMICS_BODY_SKIN_H

#include "body_mesh.h"
#include <array>

namespace wounds {

struct Matrix {
    float m[12];

    V rotate(V a) const {
        return {m[0]*a.x + m[3]*a.y + m[6]*a.z,
                m[1]*a.x + m[4]*a.y + m[7]*a.z,
                m[2]*a.x + m[5]*a.y + m[8]*a.z};
    }

    void add_point(V bind, float weight, V& sum) const {
        V p = rotate(bind);
        sum.x += (p.x + m[9]) * weight;
        sum.y += (p.y + m[10]) * weight;
        sum.z += (p.z + m[11]) * weight;
    }
};
struct Influence { float weight; unsigned index; };
struct Skin {
    std::vector<Vertex> bind;
    std::vector<Tri> tris;
    std::vector<std::array<Influence, 7>> influences;
    unsigned count = 0; // influences per vertex
};

// Decode, material queries and palette sampling access live renderer
// objects. Their outputs own all sampled data.
bool decode(void* mesh, void* object, Skin& skin);
// True only for a primitive instance with known exposed-skin texture maps.
// The same mesh may be bound to different materials by different actors.
bool skin_material(void* mesh, void* object, int index);
// Stock clothing atlas only. Footwear can share a leg atlas, so the caller
// must also restrict the affected body part.
bool cloth_material(void* mesh, void* object, int index);
// Only the stock player uses separate face and hand maps.
enum class HeadMap { Unknown, Face, Hand };
HeadMap player_map(void* mesh, void* object, int index);
bool local_palette(void* object, std::vector<Matrix>& out);
bool palette(void* object, const float roomToLevel[12], std::vector<Matrix>& out);
void pose(const Skin& skin, const std::vector<Matrix>& bones, std::vector<Vertex>& out);
bool pose(const Skin& skin, void* object, const float roomToLevel[12], std::vector<Vertex>& out);

} // namespace wounds
#endif
