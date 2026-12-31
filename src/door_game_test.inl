#include "platform_mesh_test.inl"

/* Two pieces of the office threshold in Part 2 Chapter 4. Both rooms
   share X=26.375 in level space but have different local origins. */
static unsigned char sillObject[2][256], sillMesh[2][32], sillVB[2][12];
static void* __fastcall sill_get(void* object, void* edx, int i) {
    return sillMesh[object == sillObject[1]];
}
static void __fastcall sill_position(void* buffer, void* edx, float* out, int i) {
    int right = buffer == sillVB[1];
    out[0] = (right ? -8.125f : 10.3125f) + (i == 2 ? .0625f : 0.f);
    out[1] = right ? -2.375f : -1.375f;
    out[2] = (right ? -.375f : -7.875f) + (i ? 1.5f : 0.f);
}
static void doorway_mesh_test(void) {
    static struct SceneType solid, vertices, triangles;
    unsigned char level[32] = {0}, side[2][96] = {0}, scene[16] = {0}, tb[12] = {0};
    unsigned char exit[0x94] = {0}, target[kTargetRoom + 4] = {0};
    void* meshes[] = {sillObject[0], sillObject[1]};
    void* links[] = {exit, exit};
    unsigned ids[] = {0, 1};
    float corner[4][3] = {{10.375f,-1.375f,-7.875f}, {10.375f,-1.375f,-6.375f},
                           {10.375f,1.625f,-6.375f}, {10.375f,1.625f,-7.875f}};
    float center[] = {26.38f,-2.375f,-12.125f}, out[36];
    g_rooms.count = 2;
    g_rooms.level = level;
    *(void**)(level + kLevelMeshes) = meshes;
    *(void**)(level + kLevelMeshes + 4) = meshes + 2;
    *(void**)(actor + kRoomOff) = side[0];
    *(void**)(side[0] + kRoomExits) = links;
    *(void**)(side[0] + kRoomExits + 4) = links + 2;
    *(void**)(exit + kExitTarget) = target;
    *(unsigned*)(target + kTargetRoom) = 1;
    rooms_identity((float*)(exit + kExitMatrix));
    *(void**)(exit + kExitCorners) = corner;
    *(void**)(exit + kExitCorners + 4) = corner + 4;
    *(void***)tb = scene_type(&triangles, ".?AVP_TriangleBuffer@@");
    (*(void***)tb)[kSlotGetVertexIndex] = (void*)scene_index;
    *(int*)(tb + 8) = 1;
    for (int i = 0; i < 2; ++i) {
        float* m = g_rooms.frame[i];
        g_rooms.room[i] = side[i];
        *(void**)(side[i] + kRoomLevel) = level;
        *(void**)(side[i] + kRoomMeshes) = ids + i;
        *(void**)(side[i] + kRoomMeshes + 4) = ids + i + 1;
        rooms_identity(m);
        m[9] = i ? 34.5f : 16.f;
        m[10] = i ? 0.f : -1.f;
        m[11] = i ? -12.5f : -5.f;
        *(void***)sillObject[i] = scene_type(&solid, ".?AVP_VirtualObject@@");
        *(void***)sillVB[i] = scene_type(&vertices, ".?AVP_VertexBuffer@@");
        (*(void***)sillVB[i])[kSlotGetPosition] = (void*)sill_position;
        *(int*)(sillVB[i] + 8) = 3;
        *(void**)(sillMesh[i] + 0x18) = sillVB[i];
        *(void**)(sillMesh[i] + 0x1C) = tb;
        memcpy(sillObject[i] + kWorld, m, 48);
    }
    g_mesh_count = scene_count;
    g_mesh = sill_get;
    g_calc_world = fake_refresh;
    knocked_down = 1;
    rooms_identity(g_draw);
    geometry_reset(scene);
    for (int i = 0; i < 2; ++i) {
        *(void**)(scene + kChild) = sillObject[i];
        CHECK(native_level_triangles(actor, NULL, 0, center, 9, out, 4) == 2);
        CHECK(out[i ? 15 : 6] == 26.375f && out[i ? 0 : 9] == 26.375f &&
              out[1] == -2.375f && out[10] == -2.375f && out[2] == out[11]);
    }
    *(void**)(scene + kChild) = sillObject[0];
    *(void**)(sillObject[0] + kNext) = sillObject[1];
    CHECK(native_level_triangles(actor, NULL, 0, center, 9, out, 4) == 2);
    *(void**)(sillObject[0] + kNext) = NULL;
    CHECK(native_level_triangles(actor, NULL, 0, center, 9, out, 1) == 1);
    ids[1] = 2;
    CHECK(native_level_triangles(actor, NULL, 0, center, 9, out, 4) == 1);
    ids[1] = 1;
    center[0] -= 6;
    CHECK(native_level_triangles(actor, NULL, 0, center, 9, out, 4) == 1);
    *(void**)(actor + kRoomOff) = NULL;
    knocked_down = 0;
    geometry_reset(NULL);
    memset(&g_rooms, 0, sizeof g_rooms);
    g_mesh_count = NULL;
    g_mesh = NULL;
    g_calc_world = NULL;
    if (!failed)
        puts("office doorway: hidden floor, visible floor, duplicate portal and mesh bounds ok");
}

static int doorInversions;
static int doorContacts;
static unsigned char __fastcall contact_test_door(void* object, void* edx, void* actor, float speed) {
    ++doorContacts;
    return speed > 1.f;
}
static void __fastcall invert_test_door(void* object, void* edx, void* actor) {
    unsigned char* o = object;
    ++doorInversions;
    o[kDoorReverse] = 1;
    memcpy(o + kDoorLocal, o + kDoorAcceptedLocal, 48);
    memcpy(o + kDoorFrame, o + kDoorAcceptedFrame, 48);
}

/* Mirror the trigger's activator map and an addressed DO_Animate message
   for the port door. Max stands on the negative Z side of the panel. */
static void door_trigger_test(unsigned char* object, unsigned char* blocker, const float* open) {
    unsigned char player[0x800] = {0}, map[16] = {0}, head[12] = {0}, node[36] = {0};
    unsigned char slots[11][kCharacterStride] = {0};
    unsigned char *args = image + kActivatorArgs, msg[64] = {0}, camera[kCamPaths + 4] = {0};
    unsigned char path[kPathNow + 4] = {0};
    unsigned type = 11;
    void* sender = image + kTriggerTable;
    void* items[] = { NULL, msg };
    void* list[] = { NULL, items, items + 2 };
    DoorSample leaf;
    memcpy(player, blocker, 0x4D0);
    *(unsigned*)(player + kIdOff) = 9;
    *(float*)(player + kHealthOff) = 100.f;
    player[kDeadOff] = 0;
    *(float*)(player + kPlaceOff + 44) = 95.85f;
    g_player = player;
    *(void**)(args + 1) = map;
    *(void**)(map + 4) = head;
    *(unsigned*)(map + 12) = 1;
    *(void**)(head + 4) = node;
    *(const char**)(node + 16) = "activator";
    *(unsigned*)(node + 28) = 10;
    *(unsigned*)(object + kDoorId) = 42;
    *(unsigned*)(object + kDoorId + 4) = type;
    *(void**)(object + kDoorTrack) = msg;
    *(const char**)(object + kDoorTrackName) = "open1";
    *(void**)msg = image + kAnimateTable;
    *(void**)(msg + 8) = &type;
    *(unsigned*)(msg + 12) = 42;
    *(const char**)(msg + 0x35) = "Open1";
    *(void**)(image + kCharacterTable) = slots;
    *(unsigned*)(image + kCharacterCapacity) = 11;
    *(void**)slots[10] = blocker;
    slots[10][kCharacterOccupied] = 1;
    *(unsigned*)(blocker + kIdOff) = 10;
    *(float*)(blocker + kHealthOff) = 100.f;
    blocker[kDeadOff] = 0;
    door_commands(&sender, list, args); /* same door, different actor */
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    /* A stationary player, a lateral step and an NPC pushing the panel
       must leave the character in control. A forward step reaches it
       even when the game never accepted any displacement. */
    g_door_contact = contact_test_door;
    doorContacts = 0;
    CHECK(!door_contact_detour(object, NULL, player, 0));
    *(float*)(player + kRequestedVelocity) = 3.f;
    CHECK(door_contact_detour(object, NULL, player, 3));
    door_rejected(object, player);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
    *(float*)(player + kRequestedVelocity) = 0;
    CHECK(door_contact_detour(object, NULL, blocker, 3));
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
    *(float*)(player + kRequestedVelocity + 8) = 3.f;
    CHECK(door_contact_detour(object, NULL, player, 3) && doorContacts == 4);
    CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush == 1 && leaf.blocked &&
          leaf.blocked->actor == blocker && leaf.blocked->counterSpeed == 2.4f);
    /* The game inverts the track on contact. The opener is still on
       the far side when the leaf returns through the doorway. */
    {
        float dt = g_world_dt;
        g_world_dt = .025f;
        *(float*)(player + kRequestedVelocity + 8) = 0;
        object[kDoorReverse] = 1;
        memcpy(object + kDoorLocal, open, 48);
        CHECK(door_samples(&leaf, 1, 0) == 1 && !leaf.blocked);
        CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush == 1 && leaf.blocked &&
              leaf.blocked->actor == blocker && leaf.blocked->accepted[11] == 97);
        door_rejected(object, blocker);
        CHECK(game_doors(&leaf, 1) == 1 && leaf.blocked && leaf.blocked->counterSpeed > 0 &&
              leaf.blocked->accepted[11] == 96.25f && leaf.blocked->attempted[11] == 97);
        memcpy(object + kDoorLocal, object + kDoorAcceptedLocal, 48);
        CHECK(game_doors(&leaf, 1) == 1 && leaf.blocked && leaf.blocked->accepted[11] == 96.25f);
        for (int tick = 0; tick < 24; ++tick) {
            door_rejected(object, blocker);
            game_doors(&leaf, 1);
        }
        CHECK(!leaf.playerPush && !leaf.blocked);
        object[kDoorReverse] = 0;
        *(float*)(player + kRequestedVelocity + 8) = 3.f;
        g_world_dt = dt;
    }
    /* No reaction yet, e.g. the opener is still a step away. */
    door_commands(&sender, list, args);
    door_rejected(object, player);
    CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush && leaf.blocked);
    ++*(unsigned*)(blocker + kIdOff);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
    --*(unsigned*)(blocker + kIdOff);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
    door_commands(&sender, list, args);
    door_rejected(object, player);
    door_commands(&sender, list, NULL);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
    player[kDeadOff] = 1;
    door_commands(&sender, list, args);
    door_rejected(object, player);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
    player[kDeadOff] = 0;
    door_commands(&sender, list, args);
    door_rejected(object, player);
    CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush == 1 && leaf.blocked &&
          leaf.blocked->actor == blocker && leaf.blocked->counterSpeed > 0);
    door_commands(&sender, list, NULL);
    door_rejected(object, player);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
    /* Vince opens the office two seconds before Max reaches it. The
       stalled door sends no new contact or activation when Max moves. */
    {
        float dt = g_world_dt;
        g_world_dt = 1.f / 165;
        *(float*)(player + kRequestedVelocity + 8) = 0;
        door_commands(&sender, list, args);
        object[kDoorReverse] = 1;
        for (int tick = 0; tick < 330; ++tick)
            CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        *(float*)(player + kRequestedVelocity + 8) = 3.f;
        CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush == 1 && leaf.blocked &&
              leaf.blocked->actor == blocker && leaf.blocked->counterSpeed > 0);
        /* The same opening lasts through a fall, get-up, and another
           approach. Neither holding forward nor NPC retries can loop it. */
        fallenOpener = blocker;
        const float origin = *(float*)(blocker + kPlaceOff + 44);
        for (int tick = 0; tick < 330; ++tick) {
            if (tick == 30)
                *(float*)(blocker + kPlaceOff + 44) = origin + 2.3f;
            door_rejected(object, player);
            CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        }
        fallenOpener = NULL;
        for (int tick = 0; tick < 165; ++tick) {
            if (tick == 60)
                *(float*)(blocker + kPlaceOff + 44) = origin;
            door_rejected(object, blocker);
            CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        }
        *(float*)(player + kRequestedVelocity + 8) = -2.f;
        for (int tick = 0; tick < 24; ++tick)
            CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        *(float*)(player + kRequestedVelocity + 8) = 3.f;
        CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush == 1 && leaf.blocked &&
              leaf.blocked->actor == blocker && leaf.blocked->counterSpeed == 2.4f);
        *(const char**)(msg + 0x35) = "open_end";
        door_commands(&sender, list, NULL);
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        /* In the office the original trigger stays disabled for several
           stop2/close2 cycles. At the third attempt Max was .655 m from
           the centre plane with the opener .225 m beyond it. */
        *(float*)(player + kRequestedVelocity + 8) = 0;
        *(float*)(player + kPlaceOff + 44) = 96.25f - .655f;
        *(float*)(blocker + kPlaceOff + 44) = 96.25f + .225f;
        *(const char**)(object + kDoorTrackName) = "open2";
        *(const char**)(msg + 0x35) = "open2";
        door_commands(&sender, list, args);
        g_camera = camera;
        rooms_identity((float*)(camera + kCameraMatrix));
        *(void**)(camera + kViewRoom) = g_rooms.room[0];
        g_ready.prone = 1;
        g_prone_held = pf_held;
        image[0x47e6a0] = 1;
        *(void**)(image + 0x4ac2e4) = *(void**)(image + 0x4ac2e8) = image;
        pf_keys = 0;
        for (int cycle = 0; cycle < 4; ++cycle) {
            for (int closing = 0; closing < 2; ++closing) {
                const char* track = closing ? "Close2" : "stop2";
                *(const char**)(object + kDoorTrackName) = track;
                *(const char**)(msg + 0x35) = track;
                door_commands(&sender, list, NULL);
                for (int tick = 0; tick < 240; ++tick) {
                    if (!tick)
                        door_rejected(object, blocker);
                    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
                }
            }
        }
        for (int key = 0; key < 16; ++key) {
            if ((key & (PF_FORWARD | PF_BACK)) == PF_FORWARD)
                continue;
            pf_keys = key;
            CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        }
        pf_keys = PF_FORWARD;
        image[0x47e6a0] = 0;
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        image[0x47e6a0] = 1;
        *(float*)(blocker + kPlaceOff + 44) = 96.25f - .225f;
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        *(float*)(blocker + kPlaceOff + 44) = 96.25f + .45f;
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        *(float*)(blocker + kPlaceOff + 44) = 96.25f + .225f;
        for (int attempt = 0; attempt < 4; ++attempt) {
            pf_keys = PF_FORWARD;
            CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush == 1 && leaf.blocked &&
                  leaf.blocked->actor == blocker && leaf.blocked->counterSpeed == 2.4f);
            fallenOpener = blocker;
            CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
            fallenOpener = NULL;
            *(float*)(blocker + kPlaceOff + 44) = origin + 1.6f;
            for (int tick = 0; tick < 45; ++tick)
                CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
            *(float*)(blocker + kPlaceOff + 44) = 96.25f + .225f;
            CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
            pf_keys = 0;
            for (int tick = 0; tick < 24; ++tick)
                CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        }
        *(const char**)(msg + 0x35) = "close1";
        door_commands(&sender, list, NULL);
        pf_keys = PF_FORWARD;
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        pf_keys = 0;
        g_ready.prone = 0;
        g_prone_held = NULL;
        image[0x47e6a0] = 0;
        *(void**)(image + 0x4ac2e4) = *(void**)(image + 0x4ac2e8) = NULL;
        g_camera = NULL;
        *(float*)(player + kRequestedVelocity + 8) = 3.f;
        *(float*)(player + kPlaceOff + 44) = 95.85f;
        *(float*)(blocker + kPlaceOff + 44) = origin;
        *(const char**)(object + kDoorTrackName) = "open1";
        *(const char**)(msg + 0x35) = "Open1";
        door_commands(&sender, list, args);
        *(const char**)(object + kDoorTrackName) = "stop1";
        *(const char**)(msg + 0x35) = "stop1";
        door_commands(&sender, list, NULL);
        CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush && leaf.blocked);
        float z = *(float*)(blocker + kPlaceOff + 44);
        *(float*)(blocker + kPlaceOff + 44) = z + 4.f;
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        *(float*)(blocker + kPlaceOff + 44) = z;
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        *(const char**)(object + kDoorTrackName) = "open1";
        *(const char**)(msg + 0x35) = "Open1";
        object[kDoorReverse] = 0;
        /* Reproduce Max's distance to the closed office leaf on the
           first dive contact. Walking at this distance is insufficient. */
        door_commands(&sender, list, args);
        *(const char**)(object + kDoorTrackName) = "";
        *(float*)(player + kPlaceOff + 44) = 96.25f - .715f;
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        const float incoming[] = {.68f, 0, 5.04f};
        door_pressure(g_doors.leaf, leaf.world, incoming, 1);
        CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush == 1 && leaf.blocked &&
              leaf.blocked->actor == blocker && leaf.blocked->counterSpeed == 2.4f);
        g_camera = camera;
        *(void**)(camera + kCamPaths) = path;
        *(void**)(path + kPathNow) = path;
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        g_camera = NULL;
        *(float*)(player + kPlaceOff + 44) = 95.85f;
        *(const char**)(object + kDoorTrackName) = "open1";
        CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
        g_world_dt = dt;
    }
    slots[10][kCharacterOccupied] = 0;
    door_commands(&sender, list, args);
    door_rejected(object, player);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush && !leaf.blocked);
    *(void**)(image + kCharacterTable) = NULL;
    *(unsigned*)(image + kCharacterCapacity) = 0;
    g_door_contact = NULL;
    *(unsigned*)(node + 28) = 9;
    door_commands(&sender, list, NULL);
    door_commands(object, list, args);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    *(unsigned*)(msg + 12) = 43;
    door_commands(&sender, list, args);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    *(unsigned*)(msg + 12) = 42;
    *(float*)(player + kPlaceOff + 44) = 90.f;
    door_commands(&sender, list, args);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    *(float*)(player + kPlaceOff + 44) = 95.85f;
    g_camera = camera;
    *(void**)(camera + kCamPaths) = path;
    *(void**)(path + kPathNow) = path;
    door_commands(&sender, list, args);
    g_camera = NULL;
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    CHECK(!door_opening((const unsigned char*)"open_initial") && !door_opening((const unsigned char*)"close1"));
    door_commands(&sender, list, args);
    CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush == 1);
    object[kDoorReverse] = 1;
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    object[kDoorReverse] = 0;
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    door_commands(&sender, list, args);
    door_commands(&sender, list, NULL); /* script took over the same track */
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    door_commands(&sender, list, args);
    *(const char**)(object + kDoorTrackName) = "open2";
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    *(const char**)(object + kDoorTrackName) = "open1";
    door_commands(&sender, list, args);
    CHECK(game_doors(&leaf, 1) == 1 && leaf.playerPush == 1);
    door_reset(); /* a save can reuse the same level objects */
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    door_commands(&sender, list, args);
    g_camera = camera;
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    g_camera = NULL;
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.playerPush);
    door_commands(&sender, list, args);
    /* Finish the in-flight block while the simulated player is valid. */
    memcpy(object + kDoorLocal, open, 48);
    door_reject_detour(object, NULL, blocker);
    CHECK(doorInversions == 1 && door_samples(&leaf, 1, 0) == 1 && !leaf.blocked);
    CHECK(game_doors(&leaf, 1) == 1 && leaf.world[11] == 96.25f && leaf.playerPush == 1);
    CHECK(leaf.blocked && leaf.blocked->actor == blocker &&
          leaf.blocked->accepted[11] == 96.25f && leaf.blocked->attempted[11] == 97);
    CHECK(game_doors(&leaf, 1) == 1 && !leaf.blocked && !leaf.playerPush);
    object[kDoorReverse] = 0;
    door_commands(&sender, list, args);
    door_reject_detour(object, NULL, player);
    CHECK(doorInversions == 2 && game_doors(&leaf, 1) == 1 && !leaf.blocked && !leaf.playerPush);
    object[kDoorReverse] = 0;
    door_commands(&sender, list, args);
    door_reject_detour(object, NULL, blocker);
    ++*(unsigned*)(blocker + kIdOff);
    CHECK(doorInversions == 3 && game_doors(&leaf, 1) == 1 && !leaf.blocked && !leaf.playerPush);
    object[kDoorReverse] = 0;
    door_reject_detour(object, NULL, blocker);
    CHECK(doorInversions == 4 && game_doors(&leaf, 1) == 1 && !leaf.blocked && !leaf.playerPush);
    object[kDoorReverse] = 0;
    memset(args + 1, 0, 4);
    *(void**)(object + kDoorTrack) = NULL;
    g_player = NULL;
}

/* Campaign placements in the two different mesh bases, with the room
   origin moved away from zero. The first shot can precede game_doors. */
static void cab_game_test(unsigned char object[][0x4D0]) {
    static const float truck[2][12] = {
        {1,0,0, 0,0,-1, 0,1,0, 7.008975f,-7.25f,-.5f},
        {0,0,1, 0,1,0, -1,0,0, 33.866024f,-4.5f,.491028f}
    };
    unsigned char passenger[kIdOff + 8] = {0}, slot[kCharacterStride] = {0};
    float m[12];
    CabSample sample;
    DoorSample leaf;
    door_reset();
    *(void**)(image + kCharacterTable) = slot;
    *(unsigned*)(image + kCharacterCapacity) = 1;
    *(void**)slot = passenger;
    slot[kCharacterOccupied] = 1;
    *(const char**)(slot + kCharacterName) = "::10_Containers1::truck01::enemy01";
    *(const char**)(object[0] + kDoorName) = "::10_Containers1::truck01.DO";
    *(const char**)(object[1] + kDoorName) = "::11_Containers2::TRUCK01";
    g_rooms.frame[0][10] = 3;
    rooms_identity(m);
    for (int i = 0; i < 2; ++i) {
        memcpy(object[i] + kDoorLocal, truck[i], sizeof m);
        memcpy(object[i] + kDoorFrame, m, sizeof m);
    }
    CHECK(game_cab(passenger, &sample) == 1 && sample.key == object[0]);
    CHECK(sample.world[2] == -1 && sample.world[4] == 1 && sample.world[6] == 1);
    CHECK(fabsf(sample.world[9] - 57.65625f) < .001f && fabsf(sample.world[10] - 1.0625f) < .001f &&
        fabsf(sample.world[11] + .375f) < .001f);
    CHECK(sample.count > 5 && sample.count <= MAX_CAB_PANELS);
    CHECK(sample.panel[0].center[1] + sample.panel[0].half[1] == 0);
    *(float*)(object[0] + kDoorLocal + 36) -= 20;
    CHECK(game_cab(passenger, &sample) == 1 && fabsf(sample.world[9] - 37.65625f) < .001f);
    CHECK(game_doors(&leaf, 1) == 0);
    *(const char**)(slot + kCharacterName) = "::11_Containers2::truck01::enemy01";
    CHECK(game_cab(passenger, &sample) == 1 && sample.key == object[1]);
    CHECK(sample.world[2] == 1 && sample.world[4] == 1 && sample.world[6] == -1);
    CHECK(fabsf(sample.world[9] - 80.53125f) < .001f && fabsf(sample.world[10] - 2.5625f) < .001f &&
        fabsf(sample.world[11] - .296875f) < .001f);
    *(float*)(object[1] + kDoorFrame + 36) -= 13;
    CHECK(game_cab(passenger, &sample) == 1 && fabsf(sample.world[9] - 67.53125f) < .001f);
    object[1][kDoorHidden] = 1;
    CHECK(game_cab(passenger, &sample) == -1);
    object[1][kDoorHidden] = 0;
    *(float*)(object[1] + kDoorLocal + 16) = -1;
    CHECK(game_cab(passenger, &sample) == -1);
    *(float*)(object[1] + kDoorLocal + 16) = 1;
    *(const char**)(object[1] + kDoorName) = "::11_Containers2::truck01::truck02.DO";
    CHECK(game_cab(passenger, &sample) == -1);
    door_reset();
    CHECK(game_cab(passenger, &sample) == -1);
    *(const char**)(slot + kCharacterName) = "::11_Containers2::enemy02";
    CHECK(game_cab(passenger, &sample) == 0);
    /* Part2_Level2b reuses the level address. Only the main crane is a
       carrier. The switch's transform is relative to that crane. */
    door_reset();
    *(const char**)(slot + kCharacterName) = "::cr::ride::enemy02";
    *(const char**)(object[0] + kDoorName) = "::cr::ride.DO";
    *(const char**)(object[1] + kDoorName) = "::cr::ride::switch1.DO";
    m[9] = 28.5f;
    m[10] = -3.25f;
    m[11] = -15.25f;
    memcpy(object[0] + kDoorLocal, m, sizeof m);
    CHECK(game_cab(passenger, &sample) == 1 && sample.key == object[0] && sample.openDeck);
    CHECK(sample.world[9] == 80.34375f && sample.world[10] == 2.375f && sample.world[11] == -14.78125f);
    CHECK(sample.count >= 3 && sample.count <= MAX_CAB_PANELS);
    *(float*)(object[0] + kDoorLocal + 44) = -34;
    CHECK(game_cab(passenger, &sample) == 1 && sample.world[11] == -33.53125f);
    object[0][kDoorHidden] = 1;
    CHECK(game_cab(passenger, &sample) == -1);
    *(const char**)(slot + kCharacterName) = "::cr::ride::enemy020";
    CHECK(game_cab(passenger, &sample) == 0);
    *(void**)(image + kCharacterTable) = NULL;
    *(unsigned*)(image + kCharacterCapacity) = 0;
    if (!failed)
        puts("container cab poses, scripted motion, hidden and reused carriers ok");
}

/* The room transform, the door pivot and the shape's own center are three
   different quantities. Exercise all three without a renderer or a game. */
static void door_game_test(void) {
    unsigned char head[16] = {0}, nil[24] = {0}, node[2][24] = {0};
    unsigned char db[2][0xA0] = {0}, object[2][0x4D0] = {0};
    unsigned char render[2][0x100] = {0}, mesh[0x20] = {0}, room[16] = {0};
    float vertices[8][3], m[12];
    DoorSample leaf[2];
    int i;
    door_reset();
    g_base = NULL;
    CHECK(!game_doors(leaf, 2) && !door_dynamic(render[0]));
    g_base = image;
    platform_mesh_test();
    CHECK(!game_doors(NULL, 2) && !game_doors(leaf, 0));
    g_rooms.count = 1;
    g_rooms.room[0] = room;
    rooms_identity(g_rooms.frame[0]);
    g_rooms.frame[0][9] = 50;
    *(void**)(image + kDoorPlacedTable + 12) = image + kDoorDraw;
    *(void**)(image + kDoorMap + 4) = head;
    *(void**)(image + kDoorNil) = nil;
    *(int*)(image + kDoorMap + 12) = 2;
    *(void**)(head + 4) = node[0];
    for (i = 0; i < 8; ++i) {
        vertices[i][0] = i & 1 ? 0.05f : -0.05f;
        vertices[i][1] = i & 2 ? 2.2f : 0;
        vertices[i][2] = i & 4 ? 1.2f : 0;
    }
    *(void**)(mesh + kDoorFirst) = vertices;
    *(void**)(mesh + kDoorEnd) = vertices + 8;
    for (i = 0; i < 2; ++i) {
        *(void**)(node[i]) = nil;
        *(void**)(node[i] + 4) = i ? node[0] : head;
        *(void**)(node[i] + 8) = i ? nil : node[1];
        *(void**)(node[i] + 12) = db[i];
        *(void**)(node[i] + 16) = object[i];
        *(void**)(db[i] + kDoorMesh) = mesh;
        *(void**)object[i] = image + kDoorTable;
        *(void**)(object[i] + kPlacedOff) = image + kDoorPlacedTable;
        *(void**)(object[i] + kDoorDescription) = db[i];
        *(void**)(object[i] + kDoorRender) = render[i];
        *(void**)(object[i] + kRoomOff) = room;
        *(const char**)(object[i] + kDoorName) = "::Hall::Door_R.DO";
        rooms_identity(m);
        memcpy(object[i] + kDoorLocal, m, sizeof m);
        m[9] = -40.0f + i;
        memcpy(object[i] + kDoorFrame, m, sizeof m);
    }
    g_player = NULL;
    /* A partially populated tree cannot suppress static geometry. */
    *(int*)(image + kDoorMap + 12) = 3;
    CHECK(!game_doors(leaf, 2) && !door_dynamic(render[0]));
    *(int*)(image + kDoorMap + 12) = 2;
    door_reset();
    CHECK(door_dynamic(render[0]) && !door_dynamic(mesh));
    CHECK(game_doors(leaf, 1) == 1 && door_dynamic(render[0]) && !door_dynamic(render[1]));
    CHECK(leaf[0].key == object[0] && fabsf(leaf[0].world[9] - 10) < .001f);
    CHECK(fabsf(leaf[0].world[11] - .6f) < .001f && fabsf(leaf[0].half[2] - .05f) < .001f);
    rooms_identity(m);
    m[0] = m[8] = 0;
    m[2] = -1;
    m[6] = 1;
    memcpy(object[0] + kDoorLocal, m, sizeof m);
    CHECK(game_doors(leaf, 2) == 2 && door_dynamic(render[1]));
    CHECK(fabsf(leaf[0].world[9] - 10.6f) < .001f && fabsf(leaf[0].world[11]) < .001f);
    CHECK(leaf[0].world[0] == 1 && leaf[0].world[8] == 1);
    object[0][kDoorHidden] = 1;
    CHECK(game_doors(leaf, 2) == 1 && leaf[0].key == object[1] && !door_dynamic(render[0]));
    *(void**)(node[1] + 16) = object[0];
    CHECK(game_doors(leaf, 2) == 0 && !door_dynamic(render[1]));
    *(void**)(node[1] + 16) = object[1];
    *(void**)(object[1] + kRoomOff) = head;
    CHECK(game_doors(leaf, 2) == 0 && !door_dynamic(render[1]));
    *(void**)(object[1] + kRoomOff) = room;
    *(void**)(object[1] + kDoorDescription) = db[0];
    CHECK(game_doors(leaf, 2) == 0);
    door_reset();
    object[0][kDoorHidden] = 0;
    /* A flat, Z-up panel as used in the prologue. A thin collision box
       must survive a zero-thickness face and retain a right-handed pose. */
    for (i = 0; i < 8; ++i) {
        vertices[i][0] = 0;
        vertices[i][1] = i & 2 ? 1.5f : 0;
        vertices[i][2] = i & 4 ? 2.5f : 0;
    }
    rooms_identity(m);
    m[4] = m[8] = 0;
    m[5] = -1;
    m[7] = 1;
    memcpy(object[0] + kDoorLocal, m, sizeof m);
    CHECK(game_doors(leaf, 2) == 1 && door_dynamic(render[0]));
    CHECK(leaf[0].half[0] == .75f && leaf[0].half[1] == 1.25f && leaf[0].half[2] > 0);
    CHECK(leaf[0].world[2] == -1 && leaf[0].world[6] == 1 && leaf[0].world[10] == 1.25f);
    door_reset();
    /* Port swing door. The level loader discards both mesh pointers
       before the first camera frame. A room reset may also follow. */
    {
        const float closed[] = {0,0,1, 1,0,0, 0,1,0, 0,0,0};
        const float open[] = {-1,0,0, 0,0,1, 0,1,0, 0,0,0};
        const float hinge[] = {1,0,0, 0,1,0, 0,0,1, -48.25f,1,96.25f};
        *(const char**)(object[0] + kDoorName) = "::cr::swing_door_dummy2::door1.DO";
        for (i = 0; i < 8; ++i)
            vertices[i][0] = i & 1 ? .03125f : -.03125f;
        memcpy(db[0] + kDoorInitial, closed, sizeof closed);
        rooms_identity(m);
        memcpy(object[0] + kDoorLocal, m, sizeof m);
        memcpy(object[0] + kDoorFrame, m, sizeof m);
        g_rooms.count = 0;
        door_capture();
        CHECK(g_doorLoad.count == 1 && !game_doors(leaf, 2));
        *(void**)(mesh + kDoorFirst) = *(void**)(mesh + kDoorEnd) = NULL;
        memcpy(object[0] + kDoorLocal, closed, sizeof closed);
        memcpy(object[0] + kDoorFrame, hinge, sizeof hinge);
        g_rooms.count = 1;
        door_reset();
        CHECK(game_doors(leaf, 2) == 1 && door_dynamic(render[0]));
        CHECK(leaf[0].world[9] == 2.5f && leaf[0].world[10] == 2.25f && leaf[0].world[11] == 96.25f);
        rooms_identity(m);
        m[9] = -47.15f;
        m[10] = 1.975f;
        m[11] = 96.65f;
        memcpy(object[1] + kPlaceOff, m, sizeof m);
        CHECK(game_door_placement(object[1], m) && fabsf(m[9] - 2.85f) < .001f &&
              fabsf(m[10] - 1.f) < .001f && m[11] == 96.65f);
        /* Script reverses the attempted move before the camera sees it.
           A geometry query must not consume the collision. */
        memcpy(object[0] + kDoorAcceptedLocal, closed, sizeof closed);
        memcpy(object[0] + kDoorAcceptedFrame, hinge, sizeof hinge);
        g_door_reject = invert_test_door;
        doorInversions = 0;
        door_trigger_test(object[0], object[1], open);
        g_door_reject = NULL;
        if (!failed)
            puts("player door trigger, script takeover, rollback and reload tests ok");
        memcpy(object[0] + kDoorLocal, open, sizeof open);
        CHECK(game_doors(leaf, 2) == 1 && leaf[0].world[9] == 1.75f && leaf[0].world[11] == 97);
        *(const char**)(object[0] + kDoorName) = "::cr::swing_door_dummy2::switch.DO";
        door_reset();
        CHECK(!game_doors(leaf, 2) && !door_dynamic(render[0]));
        door_capture();
        CHECK(!g_doorLoad.count);
        *(void**)(mesh + kDoorFirst) = vertices;
        *(void**)(mesh + kDoorEnd) = vertices + 8;
        memset(db[0] + kDoorInitial, 0, sizeof closed);
        rooms_identity(m);
        memcpy(object[0] + kDoorFrame, m, sizeof m);
        *(const char**)(object[0] + kDoorName) = "::bedroom1::door_locker_trigger.DO";
        door_reset();
        CHECK(!game_doors(leaf, 2));
        *(const char**)(object[0] + kDoorName) = "::Hall::Door_R.DO";
        door_reset();
    }
    /* A diagonal leaf with the yaw baked into its vertices. */
    rooms_identity(m);
    m[4] = m[8] = -1;
    memcpy(object[0] + kDoorLocal, m, sizeof m);
    for (i = 0; i < 8; ++i) {
        float w = i & 1 ? .5f : -.5f, t = i & 2 ? .03f : -.03f;
        vertices[i][0] = w + t;
        vertices[i][1] = i & 4 ? 2.5f : 0;
        vertices[i][2] = w - t;
    }
    CHECK(game_doors(leaf, 2) == 1);
    CHECK(fabsf(leaf[0].half[0] - .7071f) < .001f && leaf[0].half[2] < .05f);
    CHECK(fabsf(leaf[0].world[2] + .7071f) < .001f && leaf[0].world[4] == 1);
    *(void**)(mesh + kDoorEnd) = vertices + 1;
    door_reset();
    CHECK(game_doors(leaf, 2) == 0 && !door_dynamic(render[0]));
    /* A mercenary descends on a thin platform. The visible model can
       remain after DO_EnableCollisions(false), including between stops. */
    *(void**)(mesh + kDoorEnd) = vertices + 8;
    for (i = 0; i < 8; ++i) {
        vertices[i][0] = i & 1 ? .75f : -.625f;
        vertices[i][1] = i & 2 ? .125f : .09375f;
        vertices[i][2] = i & 4 ? .75f : -.625f;
    }
    rooms_identity(m);
    m[10] = 3.8125f;
    memcpy(object[0] + kDoorLocal, m, sizeof m);
    *(const char**)(object[0] + kDoorName) = "::library::d_lift02.DO";
    object[0][kDoorCollisions] = 1;
    door_capture();
    *(void**)(mesh + kDoorFirst) = *(void**)(mesh + kDoorEnd) = NULL;
    door_reset();
    CHECK(game_doors(leaf, 2) == 1 && leaf[0].platform && !leaf[0].platform->count);
    CHECK(leaf[0].world[10] + leaf[0].half[1] == 3.9375f && door_dynamic(render[0]));
    *(float*)(object[0] + kDoorLocal + 40) = -3.375f;
    CHECK(game_doors(leaf, 2) == 1 && leaf[0].world[10] + leaf[0].half[1] == -3.25f);
    object[0][kDoorCollisions] = 0;
    CHECK(!game_doors(leaf, 2) && door_dynamic(render[0]));
    object[0][kDoorCollisions] = 1;
    CHECK(game_doors(leaf, 2) == 1);
    door_capture();
    CHECK(!g_doorLoad.count);
    *(void**)(mesh + kDoorFirst) = vertices;
    *(void**)(mesh + kDoorEnd) = vertices + 8;
    CHECK(platform_candidate("::16_Bridge::bridge01.DO", "bridge01.do"));
    CHECK(platform_candidate("::Towerstairs::hatch.DO", "hatch.do"));
    CHECK(platform_candidate("::bomb_room::New mesh160::door01.DO", "door01.do"));
    CHECK(!platform_candidate("::elevator::button.DO", "button.do"));
    *(void**)(object[1] + kDoorDescription) = db[1];
    cab_game_test(object);
    door_reset();
    memset(image + kDoorMap, 0, 16);
    memset(image + kDoorNil, 0, 4);
    memset(image + kDoorPlacedTable + 12, 0, 4);
    memset(&g_rooms, 0, sizeof g_rooms);
    if (!failed)
        puts("door transform, static mesh exclusion, hidden and stale object tests ok");
}
