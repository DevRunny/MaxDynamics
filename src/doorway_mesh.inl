/* X_LevelRuntimeRoom::getStaticMesh (0063A300) resolves a room-local
   mesh index through the level array (00656610). These vertices are in
   room coordinates even while the renderer has the object detached. */
static void add_room_meshes(struct RoomMeshes* out, int index) {
    const unsigned char* room = g_rooms.room[index];
    const unsigned char* level = rd_ptr(room, kRoomLevel);
    const unsigned char *ids, *objects;
    size_t bytes, size, i;
    if (!level || level != g_rooms.level)
        return;
    ids = rd_ptr(room, kRoomMeshes);
    objects = rd_ptr(level, kLevelMeshes);
    bytes = (size_t)rd_ptr(room, kRoomMeshes + 4) - (size_t)ids;
    size = (size_t)rd_ptr(level, kLevelMeshes + 4) - (size_t)objects;
    if (!ids || !objects || bytes % 4 || bytes > 4 * 256 || size % 4 || size > 4 * 65536)
        return;
    for (i = 0; i < bytes && out->count < sizeof out->mesh / sizeof out->mesh[0]; i += 4) {
        unsigned id;
        void* object;
        int j;
        if (!rd(ids + i, &id, 4) || id >= size / 4 || !(object = rd_ptr(objects, 4 * id)))
            continue;
        for (j = 0; j < out->count && out->mesh[j].object != object; ++j) {}
        if (j != out->count)
            continue;
        out->mesh[j].object = object;
        out->mesh[j].frame = g_rooms.frame[index];
        out->mask |= room_mesh_bit(object);
        ++out->count;
    }
}

/* Gather the two real floors at a nearby passage before cooking the
   ragdoll mesh. A portal can also lead to stairs or a drop, so its lower
   edge alone is never treated as a floor. Only run during level scans. */
static void doorway_meshes(struct RoomMeshes* out, const struct Gather* g) {
    const unsigned char* room = rd_ptr(g->character, kRoomOff);
    const unsigned char* exits = rd_ptr(room, kRoomExits);
    size_t bytes = (size_t)rd_ptr(room, kRoomExits + 4) - (size_t)exits;
    int here;
    if (!room || !exits || !bytes || bytes % 4 || bytes > 256 * 4)
        return;
    for (here = 0; here < g_rooms.count && g_rooms.room[here] != room; ++here) {}
    if (here == g_rooms.count)
        return;
    for (size_t i = 0; i < bytes; i += 4) {
        const unsigned char* exit = rd_ptr(exits, (int)i);
        const unsigned char* begin = rd_ptr(exit, kExitCorners);
        size_t length = (size_t)rd_ptr(exit, kExitCorners + 4) - (size_t)begin;
        float corners[32][3], m[12], lo[3], hi[3];
        int other = exit_target(exit, g_rooms.count, m);
        if (other < 0 || other == here || !g_rooms.room[other] || !begin ||
            length < 36 || length > sizeof corners || length % 12 || !rd(begin, corners, length))
            continue;
        rooms_point(g_rooms.frame[here], corners[0], lo);
        memcpy(hi, lo, sizeof hi);
        for (size_t j = 1; j < length / 12; ++j) {
            float p[3];
            rooms_point(g_rooms.frame[here], corners[j], p);
            for (int k = 0; k < 3; ++k) {
                lo[k] = fminf(lo[k], p[k]);
                hi[k] = fmaxf(hi[k], p[k]);
            }
        }
        /* A body can move four metres before its next regular scan. */
        if (hi[1] - lo[1] < 1.4f || g->center[1] < lo[1] - .65f || g->center[1] > hi[1] + .5f ||
            g->center[0] < lo[0] - 5.f || g->center[0] > hi[0] + 5.f ||
            g->center[2] < lo[2] - 5.f || g->center[2] > hi[2] + 5.f)
            continue;
        if (!out->count)
            add_room_meshes(out, here);
        add_room_meshes(out, other);
    }
}
