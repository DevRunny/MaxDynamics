#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Geometry/Indexify.h>

namespace level {
// Most level triangles reuse exact vertex positions. Assign the same first-
// occurrence indices as Jolt. Hand the entire input back to Indexify for
// tolerance welds (including transitive chains), or for very dense cells.
inline bool exact_indices(const JPH::TriangleList& input, JPH::VertexList& points, JPH::IndexedTriangleList& faces) {
    using namespace JPH;
    constexpr float weld = 1.0e-4f; // Jolt/Geometry/Indexify.h
    uint size = 256;
    while (size < input.size() * 2)
        size *= 2;
    Array<uint> head(size, 0), next;
    next.reserve(input.size());
    points.reserve(input.size());
    faces.reserve(input.size());
    auto bucket = [size](int x, int y, int z) {
        return (uint(x) * 73856093u ^ uint(y) * 19349663u ^ uint(z) * 83492791u) & (size - 1);
    };
    auto index = [&](const Float3& p, uint32& out) {
        // The game bounds coordinates to +/-100000. Double keeps the
        // search margin larger than the weld distance even far from zero.
        // Offset the grid to keep ordinary integral positions inside cells.
        constexpr double margin = 0.002; // 0.000125 m at 16 cells per metre
        double x = p.x * 16.0 + .5, y = p.y * 16.0 + .5, z = p.z * 16.0 + .5;
        uint slot = bucket(int(x), int(y), int(z));
        int budget = 64;
        for (int i = int(x - margin); i <= int(x + margin); ++i)
            for (int j = int(y - margin); j <= int(y + margin); ++j)
                for (int k = int(z - margin); k <= int(z + margin); ++k) {
                    for (uint n = head[bucket(i, j, k)]; n; n = next[n - 1]) {
                        const Float3& q = points[n - 1];
                        if (p.x == q.x && p.y == q.y && p.z == q.z) {
                            out = n - 1;
                            return true;
                        }
                        if (--budget == 0 || (Vec3(p) - Vec3(q)).LengthSq() <= weld * weld)
                            return false;
                    }
                }
        out = uint(points.size());
        points.push_back(p);
        next.push_back(head[slot]);
        head[slot] = out + 1;
        return true;
    };
    for (const Triangle& triangle : input) {
        IndexedTriangle face;
        face.mMaterialIndex = triangle.mMaterialIndex;
        face.mUserData = triangle.mUserData;
        for (int k = 0; k < 3; ++k)
            if (!index(triangle.mV[k], face.mIdx[k]))
                return false;
        if (!face.IsDegenerate(points))
            faces.push_back(face);
    }
    return true;
}

inline void index_mesh(const JPH::TriangleList& input, JPH::VertexList& points, JPH::IndexedTriangleList& faces) {
    points.clear();
    faces.clear();
    if (input.size() < 64 || !exact_indices(input, points, faces))
        JPH::Indexify(input, points, faces);
}
}
