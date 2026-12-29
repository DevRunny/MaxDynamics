/* X_LevelDBDynamicMesh owns an X_LevelDBStaticMesh. The latter's
   polygon container maps IDs to faces (005F22C0). All the faces share
   the level's packed corner array. 005F19B0 reads the vertex index
   from the first four bytes of each 25-byte record. */
enum {
    kPlatformMeshTable = 0x3D2F70, kPlatformFacesTable = 0x3D2EC8, kPlatformFaceTable = 0x3D2EAC,
    kPlatformCornerBytes = 25, kPlatformFaceLimit = 32
};

static int platform_triangles(const struct DoorLeaf* d, const float point[][3],
                              int count, struct PlatformMesh* out) {
    unsigned char *mesh, *faces, *pairs, *end, *vector, *corners;
    size_t bytes, cornerCount;
    int i, faceCount, used = 0;
    if (!out)
        return 0;
    out->count = 0;
    if (!g_base || !d || !point || count < 3 || count > kDoorVertices)
        return 0;
    mesh = rd_ptr(d->description, kDoorMesh);
    if (rd_ptr(mesh, 0) != g_base + kPlatformMeshTable)
        return 0;
    faces = rd_ptr(mesh, 0x58);
    if (rd_ptr(faces, 0) != g_base + kPlatformFacesTable)
        return 0;
    pairs = rd_ptr(faces, 8);
    end = rd_ptr(faces, 12);
    bytes = (size_t)end - (size_t)pairs;
    if (!pairs || !end || !bytes || bytes % 8 || bytes / 8 > MAX_PLATFORM_TRIANGLES)
        return 0;
    faceCount = (int)(bytes / 8);
    vector = rd_ptr(faces, 0x30);
    corners = rd_ptr(vector, 4);
    end = rd_ptr(vector, 8);
    bytes = (size_t)end - (size_t)corners;
    if (!corners || (size_t)end <= (size_t)corners || bytes % kPlatformCornerBytes)
        return 0;
    cornerCount = bytes / kPlatformCornerBytes;

    /* Publish only complete meshes. A bad index must never leave a
       partial lift with a wall but no floor. */
    for (i = 0; i < faceCount; ++i) {
        unsigned char* poly = rd_ptr(pairs + 8 * i, 4);
        struct {
            unsigned char *table, *owner, *vector;
            unsigned first, length;
            float normal[3];
        } face;
        unsigned char packed[kPlatformCornerBytes * kPlatformFaceLimit];
        unsigned j, index[kPlatformFaceLimit];
        if (!poly || !rd(poly, &face, sizeof face) || face.table != g_base + kPlatformFaceTable ||
            face.vector != vector || face.length < 3 || face.length > kPlatformFaceLimit ||
            face.first > cornerCount || face.length > cornerCount - face.first ||
            face.length - 2 > (unsigned)(MAX_PLATFORM_TRIANGLES - used) ||
            !rd(corners + face.first * kPlatformCornerBytes, packed, face.length * kPlatformCornerBytes))
            return 0;
        for (j = 0; j < face.length; ++j) {
            memcpy(&index[j], packed + j * kPlatformCornerBytes, sizeof index[j]);
            if (index[j] >= (unsigned)count)
                return 0;
        }
        /* The campaign's faces include convex polygons. Fan them in
           local space, skipping collinear vertices along a straight edge. */
        for (j = 2; j < face.length; ++j) {
            const float *a = point[index[0]], *b = point[index[j - 1]], *c = point[index[j]];
            float ab[3], ac[3], cross[3], dot, *t;
            int k;
            for (k = 0; k < 3; ++k) {
                ab[k] = b[k] - a[k];
                ac[k] = c[k] - a[k];
            }
            cross[0] = ab[1]*ac[2] - ab[2]*ac[1];
            cross[1] = ab[2]*ac[0] - ab[0]*ac[2];
            cross[2] = ab[0]*ac[1] - ab[1]*ac[0];
            if (cross[0]*cross[0] + cross[1]*cross[1] + cross[2]*cross[2] > 1.e-14f) {
                dot = cross[0]*face.normal[0] + cross[1]*face.normal[1] + cross[2]*face.normal[2];
                if (!(fabsf(dot) > 0 && fabsf(dot) < 1.e12f))
                    return 0;
                t = out->triangle[used++];
                memcpy(t, a, sizeof *point);
                memcpy(t + 3, dot > 0 ? b : c, sizeof *point);
                memcpy(t + 6, dot > 0 ? c : b, sizeof *point);
            }
        }
    }
    out->count = used;
    return used != 0;
}
