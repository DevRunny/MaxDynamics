/* A quad on a raised floor and a separate triangular step. Its first
   corner starts partway through the same packed level array. */
static void platform_mesh_test(void) {
    static const float points[][3] = {
        {4,2,7}, {6,2,7}, {6,2,9}, {4,2,9},
        {8,3,7}, {8,3,9}, {9,3,9}
    };
    static const unsigned index[] = {99, 0,1,2,3, 4,5,6};
    unsigned char db[0xA0] = {0}, mesh[0x5C] = {0}, faces[0x44] = {0};
    unsigned char pairs[16] = {0}, poly[2][0x40] = {0}, vector[16] = {0};
    unsigned char corners[8 * 25] = {0};
    struct DoorLeaf d = {0};
    static PlatformMesh out;
    int i;
    d.description = db;
    *(void**)(db + kDoorMesh) = mesh;
    *(void**)mesh = image + kPlatformMeshTable;
    *(void**)(mesh + 0x58) = faces;
    *(void**)faces = image + kPlatformFacesTable;
    *(void**)(faces + 8) = pairs;
    *(void**)(faces + 12) = pairs + sizeof pairs;
    *(void**)(faces + 0x30) = vector;
    *(void**)(vector + 4) = corners;
    *(void**)(vector + 8) = corners + sizeof corners;
    for (i = 0; i < 8; ++i)
        memcpy(corners + 25 * i, index + i, sizeof *index);
    for (i = 0; i < 2; ++i) {
        *(int*)(pairs + i * 8) = 20 + i;
        *(void**)(pairs + i * 8 + 4) = poly[i];
        *(void**)poly[i] = image + kPlatformFaceTable;
        *(void**)(poly[i] + 8) = vector;
        *(int*)(poly[i] + 12) = i ? 5 : 1;
        *(int*)(poly[i] + 16) = i ? 3 : 4;
        *(float*)(poly[i] + 24) = 1;
    }
    CHECK(platform_triangles(&d, points, 7, &out) && out.count == 3);
    /* The quad's original order faces down, the step already faces up. */
    CHECK(!memcmp(out.triangle[0], points[0], sizeof points[0]));
    CHECK(!memcmp(out.triangle[0] + 3, points[2], sizeof points[0]));
    CHECK(!memcmp(out.triangle[0] + 6, points[1], sizeof points[0]));
    CHECK(!memcmp(out.triangle[1] + 3, points[3], sizeof points[0]));
    CHECK(!memcmp(out.triangle[2], points + 4, sizeof out.triangle[2]));

    /* Reject the whole object if just the last face is invalid. */
    CHECK(!platform_triangles(&d, points, 6, &out) && out.count == 0);
    *(int*)(poly[1] + 12) = -1;
    CHECK(!platform_triangles(&d, points, 7, &out) && out.count == 0);
    *(int*)(poly[1] + 12) = 5;
    *(int*)(poly[1] + 16) = 4;
    CHECK(!platform_triangles(&d, points, 7, &out) && out.count == 0);
    *(int*)(poly[1] + 16) = 3;
    *(void**)(vector + 8) = corners + sizeof corners - 1;
    CHECK(!platform_triangles(&d, points, 7, &out));
    *(void**)(vector + 8) = corners + sizeof corners;
    *(void**)(poly[1] + 8) = NULL;
    CHECK(!platform_triangles(&d, points, 7, &out));
    *(void**)(poly[1] + 8) = vector;
    *(void**)poly[1] = image + kPlatformMeshTable;
    CHECK(!platform_triangles(&d, points, 7, &out));
    *(void**)(faces + 12) = pairs + 8;
    memset(corners, 0, sizeof corners);
    CHECK(!platform_triangles(&d, points, 7, &out) && out.count == 0);
    if (!failed)
        puts("platform mesh winding, packed indices and invalid faces ok");
}
