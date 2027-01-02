#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "body_skin.h"
#include "body_atlas.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
using namespace wounds;

void check(bool good, const char* message) {
    if (!good) {
        std::fprintf(stderr, "body skin: %s\n", message);
        std::exit(1);
    }
}

bool close_to(V a, V b) {
    return std::abs(a.x-b.x) < 0.00001f && std::abs(a.y-b.y) < 0.00001f && std::abs(a.z-b.z) < 0.00001f;
}

template<typename T>
void write_field(unsigned char* object, unsigned offset, T value) {
    std::memcpy(object + offset, &value, sizeof(value));
}

float packed(float weight, unsigned char index) {
    std::memcpy(&weight, &index, 1);
    return weight;
}

struct Fixture {
    unsigned char mesh[0x20]{}, vb[0x78]{}, tb[0x30]{}, object[0x134]{};
    V positions[3] = {{0,0,0}, {1,0,0}, {0,1,0}};
    V normals[3] = {{0,0,1}, {0,0,1}, {0,0,1}};
    unsigned short indices[3] = {0,1,2};
    float weights[2][3] = {{1,0,.25f}, {0,packed(1,1),packed(.75f,1)}};
    float room[12] = {0,1,0, -1,0,0, 0,0,1, 5,4,0};
    float first[12] = {1,0,0, 0,1,0, 0,0,1, 2,0,0};
    float second[12] = {0,0,-1, 0,1,0, 1,0,0, 0,1,1};
    float* bones[2] = {first, second};

    Fixture() {
        write_field(mesh, 0x18, vb);
        write_field(mesh, 0x1c, tb);
        write_field(vb, 8, 3);
        write_field(vb, 0xc, 0x2a5);
        write_field(vb, 0x2c, positions);
        write_field(vb, 0x30, normals);
        write_field(vb, 0x5c, weights[0]);
        write_field(vb, 0x60, weights[1]);
        write_field(tb, 8, 1);
        write_field(tb, 0x2c, indices);
        write_field(object, 0x12c, bones);
        write_field(object, 0x130, bones + 2);
    }
};

void material_filter() {
    Fixture f;
    unsigned char slots[2*0x42]{}, material[0x18]{}, files[3][0xa8]{};
    void* maps[] = {files[0],files[1],files[2]};
    auto file = [&](unsigned i, const char* text) {
        write_field(files[i],0x9c,text);
        write_field(files[i],0xa0,unsigned(std::strlen(text)));
    };
    auto exposed = [&] {return skin_material(f.mesh,f.object,1);};
    auto cloth = [&] {return cloth_material(f.mesh,f.object,1);};
    auto headMap = [&] {return player_map(f.mesh,f.object,1);};
    check(!exposed() && !cloth(), "missing primitive list");
    write_field(f.object,0x11c,slots);
    write_field(f.object,0x120,slots+sizeof slots);
    write_field(slots,0x42+4,f.mesh);
    write_field(slots,0x42+12,material);
    write_field(material,0xc,maps);
    write_field(material,0x10,maps+1);
    file(0,"data\\textures\\Face_Male56_Default.jpg");
    check(exposed() && !skin_material(f.mesh,f.object,0) &&
          !skin_material(f.mesh,f.object,-1) && !skin_material(f.mesh,f.object,2) &&
          !skin_material(f.tb,f.object,1), "packed primitive ownership and bounds");
    file(1,"../sharedtextures/face_male56_grin.JPG");
    file(2,"face_male56_dead.jpg");
    write_field(material,0x10,maps+3);
    check(exposed() && !cloth(), "all animated skin frames");
    check(headMap() == HeadMap::Unknown, "NPC hands and face share a map");
    file(0,"Face_MaxPayne_default.jpg");
    file(1,"textures/face_maxpayne_grin.JPG");
    file(2,"face_maxpayne_wounded.jpg");
    check(headMap() == HeadMap::Face, "whole player face across expressions");
    file(2,"Body_154.jpg");
    check(!exposed() && !cloth() && headMap() == HeadMap::Unknown, "mixed face and clothing binding");
    file(0,"data\\textures\\Body_MaxPayne.jpg");
    file(1,"../sharedtextures/LEGS_100.JPG");
    check(cloth() && !exposed() && !cloth_material(f.mesh,f.object,0) &&
          !cloth_material(f.mesh,f.object,-1) && !cloth_material(f.mesh,f.object,2) &&
          !cloth_material(f.tb,f.object,1), "known cloth maps, primitive ownership and bounds");
    file(1,"grey.jpg");
    check(!cloth(), "one unknown frame prevents soaking");
    write_field(material,0x10,maps+1);
    for (auto good : {"Hand_MaxPayne.jpg","face_maxpayne_death.jpg","face_maxpayne_wounded.jpg",
                      "face_female06_grin.jpg","face_merc02_default.jpg"}) {
        file(0,good);
        check(exposed() && !cloth(), "known skin material");
    }
    for (auto bad : {"", "Body_MaxPayne.jpg", "face_male06_default.jpg/legs_100.jpg",
                     "G_Image 256x256", "Hat.jpg", "gloves.jpg", "face_male06_jacket.jpg",
                     "hand_maxpayne.jpg.tga", "face_male", "face_male06_default.jpg.bak"}) {
        file(0,bad);
        check(!exposed(), "reject clothing, accessories and ambiguous names");
    }
    for (auto good : {"Body_MaxPayne.jpg", "legs_maxpayne.jpg", "Body_101.jpg", "body_154.jpg",
                      "BODY_806.JPG", "legs_100.jpg", "data\\textures\\Legs_608.jpg"}) {
        file(0,good);
        check(cloth() && !exposed(), "stock coat, shirt or trouser material");
    }
    for (auto bad : {"", "G_Image 256x256", "hair_maxpayne.jpg", "Shoes_MaxPayne.jpg", "boots.jpg",
                     "FinitoBrotherHat.jpg", "PoliceRiotVisor.jpg", "Rat.jpg", "baby_payne.jpg",
                     "Body_MaxPayne.jpg/face_male56_dead.jpg", "custom_Body_101.jpg", "Body_154.jpg.bak",
                     "body_100.jpg", "legs_154.jpg", "body_999.jpg", "body_1.jpg", "legs_1010.jpg",
                     "body_15a.jpg", "Body_101.tga", "legs_102.jpg "}) {
        file(0,bad);
        check(!cloth(), "unknown, accessory and non-clothing materials cannot absorb blood");
    }
    file(0,"Body_MaxPayne.jpg");
    write_field(files[0],0xa0,~0u);
    check(!cloth(), "invalid clothing map length");
    file(0,"Hand_MaxPayne.jpg");
    check(headMap() == HeadMap::Hand, "hands never belong to the face mask");
    write_field(files[0],0xa0,~0u);
    check(!exposed(), "invalid length fails closed");
    write_field(files[0],0xa0,18u);
    write_field(files[0],0x9c,reinterpret_cast<void*>(1));
    check(!exposed() && !cloth(), "bad filename pointer");
    write_field(material,0x10,reinterpret_cast<unsigned char*>(maps)+3);
    check(!exposed() && !cloth(), "truncated map table");
    std::puts("Wounds: packed skin material, animation, glove, fabric and unknown binding filters OK");
}

void transform() {
    Fixture f;
    Skin s;
    check(decode(f.mesh, f.object, s) && s.bind.size() == 3 && s.tris.size() == 1 && s.count == 2 &&
          s.tris.front().c == 2, "read mesh, faces and influence count");
    check(s.influences[2][1].weight == f.weights[1][2] && s.influences[2][1].index == 1 &&
          s.influences[2][1].weight != .75f, "packed weight preserves the index byte");
    std::vector<Matrix> bones;
    check(palette(f.object, f.room, bones) && bones.size() == 2, "copy bone palette");
    std::vector<Vertex> live, cached;
    check(pose(s, f.object, f.room, live) && live.size() == 3, "pose from draw object");
    check(close_to(live[0].p, {5,6,0}) && close_to(live[1].p, {4,4,0}) &&
          close_to(live[2].p, {3.25f,4.5f,.75f}), "bone then room transform, blended position");
    check(close_to(live[0].n, {0,0,1}) && close_to(live[1].n, {0,1,0}) &&
          close_to(live[2].n, {0,.9486833f,.3162278f}), "normals rotate and normalize without translation");
    f.first[9] = 100;
    f.positions[0].y = -9;
    f.weights[0][0] = 0;
    pose(s, bones, cached);
    check(cached.size() == 3 && close_to(cached[0].p, live[0].p), "snapshot has no live dependencies");
    bones.pop_back();
    pose(s, bones, cached);
    check(cached.empty(), "truncated palette rejected");
}

void painted_vertices() {
    Fixture f;
    Skin skin;
    std::vector<Matrix> bones;
    check(decode(f.mesh, f.object, skin) && palette(f.object, f.room, bones), "layer fixture");
    skin.bind.push_back({{1,1,0}, {0,0,1}});
    skin.influences.push_back(skin.influences[2]);
    skin.tris.push_back({2,1,3});
    Atlas atlas;
    atlas.faces = {16, 18, 17, 26}; // section 17..18, two shared vertices
    std::vector<Vertex> full;
    std::vector<LayerVertex> expected, drawn;
    auto compare = [&] {
        layer(atlas, skin, bones, drawn, 17, 32);
        check(drawn.size() == 6 && drawn.size() == expected.size(), "only painted section faces emitted");
        for (size_t i = 0; i < drawn.size(); ++i) {
            const auto& a = drawn[i];
            const auto& b = expected[i];
            check(close_to({a.x, a.y, a.z}, {b.x, b.y, b.z}) && a.u == b.u && a.v == b.v,
                  "sparse positions and per-face UVs match full skinning");
        }
    };
    for (int pass = 0; pass < 3; ++pass) {
        bones[1].m[9] += .4f;
        pose(skin, bones, full);
        layer(atlas, full, skin.tris, expected, 17, 32);
        compare();
    }
    // Poison a normal and an unused vertex. Neither should be read for the overlay.
    skin.bind[2].n.x = std::numeric_limits<float>::quiet_NaN();
    skin.bind.push_back({});
    skin.influences.push_back({});
    skin.influences.back()[0].index = 999;
    skin.tris.push_back({0, 3, 4});
    compare();
    atlas.faces.push_back(19);
    layer(atlas, skin, bones, drawn, 17, 32);
    check(drawn.empty(), "invalid visible bone leaves no partial triangles");
    atlas.faces = {16, 26};
    layer(atlas, skin, bones, drawn, 17, 32);
    check(drawn.empty(), "other sections produce no overlay");
}

void invalid_input() {
    Fixture f;
    Skin s;
    check(decode(f.mesh, f.object, s), "setup");
    f.indices[0] = 3;
    check(!decode(f.mesh, f.object, s) && s.bind.empty(), "bad index leaves no stale output");
    f.indices[0] = 0;
    f.weights[1][2] = packed(.75f, 2);
    check(!decode(f.mesh, f.object, s), "bone index outside palette");
    f.weights[1][2] = std::numeric_limits<float>::quiet_NaN();
    check(!decode(f.mesh, f.object, s), "nonfinite weight");
    f.weights[1][2] = packed(.75f, 1);
    write_field(f.vb, 8, -1);
    check(!decode(f.mesh, f.object, s), "invalid count rejected before allocation");
    write_field(f.vb, 8, 3);
    check(!decode(nullptr, f.object, s) && !decode(f.mesh, nullptr, s), "null inputs");
    std::vector<Matrix> bones;
    f.first[0] = std::numeric_limits<float>::infinity();
    check(!palette(f.object, f.room, bones) && bones.empty(), "nonfinite matrix");
    f.first[0] = 1;
    void* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    check(page != nullptr, "guarded memory fixture");
    f.bones[1] = static_cast<float*>(page);
    check(!palette(f.object, f.room, bones) && bones.empty(), "unreadable matrix discards partial snapshot");
    write_field(f.vb, 0x30, page);
    check(!decode(f.mesh, f.object, s) && s.bind.empty(), "unreadable normal stream");
    VirtualFree(page, 0, MEM_RELEASE);
    write_field(f.object, 0x130, f.bones);
    check(!palette(f.object, f.room, bones), "empty palette");
}
} // namespace

int main() {
    material_filter();
    transform();
    painted_vertices();
    invalid_input();
    std::puts("body skin: decode, palette, painted vertices and guarded reads passed");
    return 0;
}
