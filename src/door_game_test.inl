#include "platform_mesh_test.inl"

static int doorInversions;
static void __fastcall invert_test_door(void* object, void* edx, void* actor) {
    unsigned char* o = object;
    ++doorInversions;
    memcpy(o + kDoorLocal, o + kDoorAcceptedLocal, 48);
    memcpy(o + kDoorFrame, o + kDoorAcceptedFrame, 48);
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
        memcpy(object[0] + kDoorLocal, open, sizeof open);
        g_door_reject = invert_test_door;
        doorInversions = 0;
        door_reject_detour(object[0], NULL, object[1]);
        CHECK(doorInversions == 1 && door_samples(leaf, 2, 0) == 1 && !leaf[0].blocked);
        CHECK(game_doors(leaf, 2) == 1 && leaf[0].world[11] == 96.25f);
        CHECK(leaf[0].blocked && leaf[0].blocked->actor == object[1] &&
              leaf[0].blocked->accepted[11] == 96.25f && leaf[0].blocked->attempted[11] == 97);
        CHECK(game_doors(leaf, 2) == 1 && !leaf[0].blocked);
        g_player = object[1];
        door_reject_detour(object[0], NULL, object[1]);
        g_player = NULL;
        CHECK(doorInversions == 2 && game_doors(leaf, 2) == 1 && !leaf[0].blocked);
        door_reject_detour(object[0], NULL, object[1]);
        ++*(unsigned*)(object[1] + kIdOff);
        CHECK(doorInversions == 3 && game_doors(leaf, 2) == 1 && !leaf[0].blocked);
        g_door_reject = NULL;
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
