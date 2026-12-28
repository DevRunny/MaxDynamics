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
