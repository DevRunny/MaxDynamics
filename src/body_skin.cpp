#include "body_skin.h"
#include "rooms.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <excpt.h>
#include <new>
#include <utility>

namespace wounds {
namespace {

// Max Payne 1.05, 32-bit P_D3DSkinMesh and its active draw object.
static_assert(sizeof(void*) == 4 && sizeof(V) == 12 && sizeof(Matrix) == 48);
constexpr unsigned maxBones = 256, maxVertices = 32768, maxFaces = 65536;

// Keep SEH in a leaf with no C++ objects to unwind. Never retain a pointer
// into the game or let a worker access memory from the draw callback.
bool read(const void* base, size_t offset, void* dest, size_t bytes) {
    uintptr_t address = reinterpret_cast<uintptr_t>(base);
    if (address < 0x10000 || offset > UINTPTR_MAX - address || bytes > UINTPTR_MAX - address - offset)
        return false;
    __try {
        std::memcpy(dest, reinterpret_cast<const void*>(address + offset), bytes);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template<typename T>
bool field(const void* object, size_t offset, T& out) {
    return read(object, offset, &out, sizeof(out));
}

// Match complete stock filenames, never a partial word in a folder,
// a colour, a bone name or the primitive number. NPCs often use their
// Face atlas for both head and hands. Max has a separate hand texture.
bool skin_file(const char* file) {
    if (!_stricmp(file, "hand_maxpayne.jpg")) return true;
    if (_strnicmp(file, "face_", 5)) return false;
    const char* id = file + 5;
    if (!_strnicmp(id, "maxpayne_", 9)) {
        const char* frame = id + 9;
        return !_stricmp(frame, "default.jpg") || !_stricmp(frame, "grin.jpg") ||
               !_stricmp(frame, "death.jpg") || !_stricmp(frame, "wounded.jpg");
    }
    if (!_strnicmp(id, "female", 6)) id += 6;
    else if (!_strnicmp(id, "male", 4) || !_strnicmp(id, "merc02_", 7)) id += 4;
    else return false;
    if (id[0] < '0' || id[0] > '9' || id[1] < '0' || id[1] > '9' || id[2] != '_') return false;
    const char* frame = id + 3;
    return !_stricmp(frame,"default.jpg") || !_stricmp(frame,"grin.jpg") || !_stricmp(frame,"dead.jpg");
}

bool cloth_file(const char* file) {
    // Stock character bindings in Max Payne 1.05. Only the listed atlas
    // numbers are clothing. Body and Legs have different sets of IDs.
    static constexpr unsigned short bodies[] = {
        101,102,103,110,111,123,130,131,132,133,134,136,137,138,139,140,
        142,143,150,151,152,153,154,201,202,203,206,207,208,231,233,300,
        303,310,311,313,401,402,403,413,414,422,610,611,803,804,805,806
    };
    static constexpr unsigned short legs[] = {
        100,101,102,103,104,110,111,113,114,115,200,201,202,203,204,205,
        206,207,208,209,210,212,213,214,230,243,252,300,301,605,606,607,608
    };
    bool body = !_strnicmp(file, "body_", 5);
    if (!body && _strnicmp(file, "legs_", 5)) return false;
    const char* id = file + 5;
    if (!_stricmp(id, "maxpayne.jpg")) return true;
    int number = 0;
    for (int i = 0; i < 3; ++i) {
        if (id[i] < '0' || id[i] > '9') return false;
        number = number * 10 + (id[i] - '0');
    }
    if (_stricmp(id + 3, ".jpg")) return false;
    return body ? std::binary_search(bodies, bodies + sizeof bodies / sizeof bodies[0], number)
                : std::binary_search(legs, legs + sizeof legs / sizeof legs[0], number);
}

using FileFilter = bool (*)(const char*);
bool matching_map(const void* map, FileFilter matches) {
    // P_Map::construct stores the resolved filename at +0x98. The
    // temporary path at +0x0c can be cleared before the first draw.
    struct Name { const char* text; unsigned length; } name;
    char path[1024];
    if (!field(map, 0x9c, name) || !name.length || name.length >= sizeof path ||
        !read(name.text, 0, path, name.length+1) || path[name.length] ||
        std::memchr(path, 0, name.length)) return false;
    const char* file = path;
    for (auto p = path; *p; ++p)
        if (*p == '/' || *p == '\\') file = p + 1;
    return matches(file);
}

bool palette_range(void* object, const void*& start, unsigned& count) {
    uintptr_t range[2];
    if (!field(object, 0x12c, range) || range[0] < 0x10000 || range[1] <= range[0] ||
        (range[1] - range[0]) % sizeof(void*) != 0) return false;
    count = (range[1] - range[0]) / sizeof(void*);
    start = reinterpret_cast<const void*>(range[0]);
    return count <= maxBones;
}

bool valid(const Matrix& mat) {
    for (float a : mat.m)
        if (!(std::abs(a) < 1e5f)) return false;
    for (int i = 0; i < 9; i += 3) {
        const float* p = mat.m + i;
        float s = p[0]*p[0] + p[1]*p[1] + p[2]*p[2];
        if (s < 1e-6f || s > 10000.0f) return false;
    }
    return true;
}

bool valid(V p) {
    return std::abs(p.x) < 1e5f && std::abs(p.y) < 1e5f && std::abs(p.z) < 1e5f;
}

float length_squared(V n) { return n.x*n.x + n.y*n.y + n.z*n.z; }

bool read_mesh(void* mesh, void* object, Skin& s) {
    const void* start;
    unsigned boneCount;
    const void *vb, *tb, *positions, *normals, *indices;
    unsigned vertices, faces, format;
    if (!palette_range(object, start, boneCount) ||
        !field(mesh, 0x18, vb) || !field(mesh, 0x1c, tb) ||
        !field(vb, 8, vertices) || vertices < 3 || vertices > maxVertices ||
        !field(tb, 8, faces) || !faces || faces > maxFaces ||
        !field(vb, 0xc, format) || !field(vb, 0x2c, positions) ||
        !field(vb, 0x30, normals) || !field(tb, 0x2c, indices)) return false;
    s.count = (format >> 8) & 7;
    if (!s.count) return false;

    std::vector<V> data(vertices);
    if (!read(positions, 0, data.data(), vertices * sizeof(V))) return false;
    s.bind.resize(vertices);
    for (unsigned i = 0; i < vertices; ++i) {
        if (!valid(data[i])) return false;
        s.bind[i].p = data[i];
    }
    if (!read(normals, 0, data.data(), vertices * sizeof(V))) return false;
    for (unsigned i = 0; i < vertices; ++i) {
        if (!valid(data[i]) || length_squared(data[i]) > 16.0f) return false;
        s.bind[i].n = data[i];
    }

    std::vector<uint16_t> ids(faces * 3);
    if (!read(indices, 0, ids.data(), ids.size() * sizeof(uint16_t))) return false;
    s.tris.reserve(faces);
    for (unsigned i = 0; i < ids.size(); i += 3) {
        Tri t{ids[i], ids[i+1], ids[i+2]};
        if (t.a >= vertices || t.b >= vertices || t.c >= vertices) return false;
        s.tris.push_back(t);
    }

    s.influences.resize(vertices);
    std::vector<float> weights(vertices);
    for (unsigned k = 0; k < s.count; ++k) {
        const void* stream;
        if (!field(vb, 0x5c + 4*k, stream) ||
            !read(stream, 0, weights.data(), vertices * sizeof(float))) return false;
        for (unsigned i = 0; i < vertices; ++i) {
            // The driver uses the low byte as the bone index and the complete
            // word as the weight. Masking the byte changes the visible pose.
            unsigned char bone;
            std::memcpy(&bone, &weights[i], 1);
            float w = weights[i];
            if (!(w >= 0.0f && w <= 1.0001f) || bone >= boneCount) return false;
            s.influences[i][k] = {w, bone};
        }
    }
    for (const auto& influences : s.influences) {
        float total = 0;
        for (unsigned k = 0; k < s.count; ++k) total += influences[k].weight;
        if (!(total > .95f && total < 1.05f)) return false;
    }
    return true;
}

bool matching_material(void* mesh, void* object, int index, FileFilter matches) {
    // Retail x86 P_VirtualObject holds packed P_PrimitiveInstances.
    // Validate the slot against the current draw, including shared meshes.
    constexpr unsigned stride = 0x42;
    uintptr_t slots[2], maps[2];
    const void *primitive, *material;
    if (!mesh || index < 0 || !field(object,0x11c,slots) || slots[0] < 0x10000 ||
        slots[1] <= slots[0] || (slots[1]-slots[0]) % stride ||
        unsigned(index) >= (slots[1]-slots[0])/stride) return false;
    auto instance = reinterpret_cast<const void*>(slots[0] + unsigned(index)*stride);
    if (!field(instance,4,primitive) || primitive != mesh || !field(instance,0xc,material) ||
        !field(material,0xc,maps) || maps[0] < 0x10000 || maps[1] <= maps[0] ||
        (maps[1]-maps[0]) % sizeof(void*)) return false;
    unsigned count = (maps[1]-maps[0]) / sizeof(void*);
    // Facial animation can switch maps while the wound persists. Reject
    // mixed or unknown bindings, including anonymous G_Image resources.
    const void* textures[8];
    if (count > 8 || !read(reinterpret_cast<const void*>(maps[0]), 0, textures, count*sizeof(void*)))
        return false;
    for (unsigned i = 0; i < count; ++i)
        if (!matching_map(textures[i], matches)) return false;
    return true;
}

} // namespace

bool skin_material(void* mesh, void* object, int index) {
    return matching_material(mesh, object, index, skin_file);
}

bool cloth_material(void* mesh, void* object, int index) {
    return matching_material(mesh, object, index, cloth_file);
}

HeadMap player_map(void* mesh, void* object, int index) {
    if (matching_material(mesh, object, index, [](const char* name) {
            return !_strnicmp(name, "face_maxpayne_", 14) && skin_file(name);
        })) return HeadMap::Face;
    if (matching_material(mesh, object, index, [](const char* name) {
            return !_stricmp(name, "hand_maxpayne.jpg");
        })) return HeadMap::Hand;
    return HeadMap::Unknown;
}

bool decode(void* mesh, void* object, Skin& skin) {
    Skin fresh;
    try {
        if (read_mesh(mesh, object, fresh)) {
            skin = std::move(fresh);
            return true;
        }
    } catch (const std::bad_alloc&) {}
    skin = {};
    return false;
}

bool local_palette(void* object, std::vector<Matrix>& out) {
    const void* start;
    const void* pointers[maxBones];
    unsigned n;
    out.clear();
    if (!palette_range(object, start, n) || !read(start, 0, pointers, n * sizeof(void*))) return false;
    try {
        out.resize(n);
    } catch (const std::bad_alloc&) {
        return false;
    }
    for (unsigned i = 0; i < n; ++i) {
        if (!field(pointers[i], 0, out[i]) || !valid(out[i])) {
            out.clear();
            return false;
        }
    }
    return true;
}

bool palette(void* object, const float roomToLevel[12], std::vector<Matrix>& out) {
    Matrix room;
    out.clear();
    if (!read(roomToLevel, 0, &room, sizeof(room)) || !valid(room) || !local_palette(object, out))
        return false;
    for (auto& bone : out)
        rooms_compose(room.m, bone.m, bone.m);
    return true;
}

void pose(const Skin& skin, const std::vector<Matrix>& bones, std::vector<Vertex>& out) {
    const auto& src = skin.bind;
    if (src.empty() || src.size() != skin.influences.size() ||
        skin.count == 0 || skin.count > 7 || bones.empty()) {
        out.clear();
        return;
    }
    try {
        out.resize(src.size());
    } catch (const std::bad_alloc&) {
        out.clear();
        return;
    }
    for (unsigned i = 0; i < src.size(); ++i) {
        V p{}, n{};
        const auto& influences = skin.influences[i];
        for (unsigned k = 0; k < skin.count; ++k) {
            Influence f = influences[k];
            if (f.index >= bones.size()) {
                out.clear();
                return;
            }
            const Matrix& m = bones[f.index];
            m.add_point(src[i].p, f.weight, p);
            V normal = m.rotate(src[i].n);
            n.x += normal.x * f.weight;
            n.y += normal.y * f.weight;
            n.z += normal.z * f.weight;
        }
        if (!valid(p) || !valid(n)) {
            out.clear();
            return;
        }
        float sq = length_squared(n);
        float scale = sq > 1e-12f ? 1.0f / std::sqrt(sq) : 0.0f;
        out[i] = {p, {n.x * scale, n.y * scale, n.z * scale}};
    }
}

bool pose(const Skin& skin, void* object, const float roomToLevel[12], std::vector<Vertex>& out) {
    std::vector<Matrix> bones;
    if (!palette(object, roomToLevel, bones)) {
        out.clear();
        return false;
    }
    pose(skin, bones, out);
    return !out.empty();
}

} // namespace wounds
