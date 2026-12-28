// Exercise both animation layers and the two native paths to damage.
// The enemy can stay in a looping attack while Max or an ally moves.
static unsigned char meleeFriend[sizeof actor], meleePose[2][kChoiceBytes];
static int meleeCreated, meleeHits, meleeWaves, meleeAllow;

static void __fastcall melee_capture(void* anims, void* edx, void* lower, void* upper, int keep, int turn) {
    memcpy(meleePose[0], lower, kChoiceBytes);
    memcpy(meleePose[1], upper, kChoiceBytes);
}

static void __fastcall melee_create(void* sys, void* edx, void* msg, unsigned owner, void* here, const float* from,
                                    const float* at, const float* axes, void* extra) {
    ++meleeCreated;
}

static int __fastcall melee_damage(void* who, void* edx, float amount, int type, void* shooter, void* bone) {
    CHECK(who == g_player && shooter == actor);
    ++meleeHits;
    return 17;
}

static void __fastcall melee_wave(void* shot, void* edx, void* message) {
    ++meleeWaves;
    CHECK(!bullet_detour(meleeFriend, NULL, 9, 0, actor, NULL));
    CHECK(bullet_detour(g_player, NULL, 9, 0, actor, NULL) == 17);
}

static int __fastcall melee_flight(void* shot, void* edx, void* time) {
    unsigned char blast[0x50] = {0};
    CHECK(g_swing == gun_lookup(123));
    CHECK(!bullet_detour(meleeFriend, NULL, 1, 0, actor, NULL));
    CHECK(bullet_detour(g_player, NULL, 1, 0, actor, NULL) == (meleeAllow ? 17 : 0));
    *(unsigned*)(bullet + kShotOwnerOff) = 124; // direct contact changes attribution
    *(float*)(blast + 0x34) = .8f;
    blast[0x42] = 1;
    explosion_detour(shot, NULL, blast);
    return 17;
}

static void melee_stride_test(int id, void* anims, float* maxAt, float* friendAt) {
    unsigned char action[kChoiceBytes] = {0}, legs[kChoiceBytes] = {0};
    const int steps[] = {142, 2, 72, 212, 141, 1, 10, 11};
    maxAt[11] = 5.f;
    friendAt[11] = -1.f;
    for (int i = 0; i < sizeof steps / sizeof *steps; ++i) {
        int step = steps[i];
        g_gun_frame += 2;
        guns_actor(actor);
        // Recorded after stowing a pistol: the selector keeps the
        // torso at stand 12 while the legs are already running at 142.
        *(int*)(action + kChoiceNumber) = 12;
        *(int*)(legs + kChoiceNumber) = step;
        *(int*)(legs + kChoiceMessageNumber) = step;
        *(float*)(legs + kChoiceTime) = .32f;
        legs[kChoiceSpeaks] = 1;
        play_detour(anims, NULL, action, legs, 1, 2);
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == step && meleePose[0][kChoiceStarts]);
        CHECK(*(int*)(meleePose[0] + kChoiceTransition) == 5 && !meleePose[0][kChoiceSpeaks]);
        CHECK(!memcmp(meleePose[1], legs, sizeof legs) && *(int*)(action + kChoiceNumber) == 12);
        // A blocked looping swing must not restart that stride.
        *(int*)(action + kChoiceNumber) = *(int*)(action + kChoiceMessageNumber) = 310 + id;
        action[kChoiceStarts] = action[kChoiceSpeaks] = 1;
        play_detour(anims, NULL, action, legs, 1, 2);
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == step && !meleePose[0][kChoiceStarts]);
        CHECK(!meleePose[0][kChoiceSpeaks] && !memcmp(meleePose[1], legs, sizeof legs));
        action[kChoiceStarts] = action[kChoiceSpeaks] = 0;
        maxAt[11] = 1.35f;
        friendAt[11] = .68f;
        guns_actor(meleeFriend);
        play_detour(anims, NULL, action, legs, 1, 2);
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == step && !meleePose[0][kChoiceSpeaks]);
        friendAt[11] = -1.f;
        play_detour(anims, NULL, action, legs, 1, 2);
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == 310 + id && meleePose[0][kChoiceStarts]);
        CHECK(meleePose[0][kChoiceSpeaks] && *(int*)(meleePose[0] + kChoiceMessageNumber) == 310 + id);
        CHECK(*(float*)(meleePose[0] + kChoiceTime) == 0 && !memcmp(meleePose[1], legs, sizeof legs));
        maxAt[11] = 5.f;
        play_detour(anims, NULL, action, legs, 1, 2);
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == step && meleePose[0][kChoiceStarts]);
        CHECK(meleePose[0][kChoiceSpeaks] && *(int*)(meleePose[0] + kChoiceMessageNumber) == 12);
        *(int*)(legs + kChoiceNumber) = 12;
        legs[kChoiceSpeaks] = 0;
        play_detour(anims, NULL, action, legs, 1, 2);
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == 12 && meleePose[0][kChoiceStarts]);
        play_detour(anims, NULL, action, legs, 1, 2);
        CHECK(!meleePose[0][kChoiceStarts] && !meleePose[0][kChoiceSpeaks]);
    }
    // Both layers must never be waiting on the other to start.
    *(int*)(legs + kChoiceNumber) = 142;
    *(int*)(legs + kChoiceTransition) = 5;
    legs[kChoiceStarts] = 1;
    play_detour(anims, NULL, action, legs, 1, 2);
    CHECK(*(int*)(meleePose[0] + kChoiceTransition) == 1 && meleePose[0][kChoiceStarts]);
    CHECK(!memcmp(meleePose[1], legs, sizeof legs));
    gun_start_clip(action, 45, 0, .08f);
    gun_start_messages(action, 45);
    play_detour(anims, NULL, action, legs, 1, 2);
    CHECK(!memcmp(meleePose[0], action, sizeof action));
    maxAt[11] = 1.35f;
    friendAt[11] = .68f;
}

static void melee_guard_test(void) {
    float *maxAt = (float*)(image + kPlaceOff), *friendAt = (float*)(meleeFriend + kPlaceOff);
    unsigned char lower[kChoiceBytes] = {0}, upper[kChoiceBytes] = {0}, message[0x60] = {0};
    void* anims = image + 100;
    void* playerAnims = image + 150;
    *(int*)(lower + kChoiceNumber) = 2;
    lower[kChoiceStarts] = 1;
    g_play = melee_capture;
    for (int id = kPipe; id <= kBat; ++id) {
        const char* type = id == kPipe ? "bullet_leadpipe" : "bullet_baseballbat";
        float limit = id == kPipe ? 1.6f : 1.9f;
        struct GunOwner* o;
        fallback_scene(id);
        o = gun_lookup(123);
        *(unsigned*)(image + kIdOff) = 987;
        *(void**)(image + kAnimsOff) = playerAnims;
        memcpy(meleeFriend, actor, sizeof actor);
        *(unsigned*)(meleeFriend + kIdOff) = 124;
        *(void**)(meleeFriend + kAnimsOff) = image + 200;
        *(int*)(meleeFriend + kWeaponOff) = 7;
        friendAt[11] = -1;
        CHECK(gun_record(meleeFriend));
        maxAt[11] = limit + .01f;
        CHECK(!melee_reaches(o));
        maxAt[11] = limit;
        CHECK(melee_reaches(o));
        maxAt[11] = -1;
        CHECK(!melee_reaches(o));
        maxAt[9] = maxAt[11] = 1;
        CHECK(!melee_reaches(o));
        maxAt[9] = 0;
        maxAt[10] += 1;
        CHECK(!melee_reaches(o));
        maxAt[10] = kStands;
        maxAt[11] = 1.35f;
        friendAt[11] = .68f;
        CHECK(!melee_reaches(o));
        maxAt[9] = .85f;
        maxAt[11] = 1.30f;
        friendAt[11] = 1.f;
        CHECK(!melee_reaches(o)); // between the weapon and the edge of its arc
        maxAt[9] = 0;
        maxAt[11] = 1.35f;
        friendAt[11] = .68f;
        friendAt[9] = .85f;
        CHECK(melee_reaches(o));
        friendAt[9] = 0;
        friendAt[11] = 1.9f;
        CHECK(melee_reaches(o));
        friendAt[11] = .68f;
        *(float*)(meleeFriend + kHealthOff) = 0;
        CHECK(melee_reaches(o));
        *(float*)(meleeFriend + kHealthOff) = 100;
        melee_stride_test(id, anims, maxAt, friendAt);
        for (int base = 280; base <= 370; base += 30) {
            g_gun_frame += 2;
            guns_actor(actor);
            guns_actor(meleeFriend);
            *(int*)(upper + kChoiceNumber) = base + id;
            *(int*)(upper + kChoiceMessageNumber) = 310 + id;
            upper[kChoiceStarts] = upper[kChoiceSpeaks] = 1;
            play_detour(anims, NULL, lower, upper, 1, 2);
            CHECK(!memcmp(meleePose[0], lower, kChoiceBytes) && *(int*)(meleePose[1]+kChoiceNumber) == 12);
            CHECK(meleePose[1][kChoiceStarts] && !meleePose[1][kChoiceSpeaks]);
            CHECK(upper[kChoiceStarts] && upper[kChoiceSpeaks] && *(int*)(upper+kChoiceNumber) == base + id);
            play_detour(playerAnims, NULL, lower, upper, 1, 2);
            CHECK(!memcmp(meleePose[1], upper, kChoiceBytes));
            upper[kChoiceStarts] = upper[kChoiceSpeaks] = 0;
            play_detour(anims, NULL, lower, upper, 1, 2);
            CHECK(!meleePose[1][kChoiceStarts] && !meleePose[1][kChoiceSpeaks]);
            friendAt[9] = .85f;
            play_detour(anims, NULL, lower, upper, 1, 2);
            CHECK(meleePose[1][kChoiceStarts] && meleePose[1][kChoiceSpeaks]);
            CHECK(*(int*)(meleePose[1]+kChoiceNumber) == base + id &&
                  *(int*)(meleePose[1]+kChoiceMessageNumber) == 310 + id);
            play_detour(anims, NULL, lower, upper, 1, 2);
            CHECK(!memcmp(meleePose[1], upper, kChoiceBytes));
            friendAt[9] = 0;
            play_detour(anims, NULL, lower, upper, 1, 2);
            CHECK(meleePose[1][kChoiceSpeaks] && *(int*)(meleePose[1]+kChoiceMessageNumber) == 12);
        }
        // While the enemy attacks, the game can send a separate frame
        // event without changing the walking or upper-body animation.
        *(int*)(upper + kChoiceNumber) = 12;
        upper[kChoiceSpeaks] = 1;
        play_detour(anims, NULL, lower, upper, 1, 2);
        CHECK(!meleePose[1][kChoiceSpeaks]);
        *(int*)(upper + kChoiceMessageNumber) = 45;
        play_detour(anims, NULL, lower, upper, 1, 2);
        CHECK(!memcmp(meleePose[1], upper, kChoiceBytes));
        g_gun_create = melee_create;
        strcpy_s((char*)message + kCreateName, 28, type);
        meleeCreated = meleeHits = meleeWaves = 0;
        friendAt[9] = .85f;
        gun_create(system_object, NULL, message, 123, room, NULL, NULL, NULL, NULL);
        friendAt[9] = 0;
        gun_create(system_object, NULL, message, 123, room, NULL, NULL, NULL, NULL);
        CHECK(meleeCreated == 1);
        g_bullet = melee_damage;
        g_flight = melee_flight;
        g_explode = melee_wave;
        memset(round_type, 0, sizeof round_type);
        *(const char**)(round_type + kTypeName) = type;
        round_type[kTypeHarmsOff] = 1;
        gun_init(bullet, NULL, 123, round_type, room, maxAt+9, maxAt+9, maxAt);
        CHECK(g_swingCount == 1);
        *(float*)(bullet + kShotWayOff + 8) = 20;
        CHECK(!near_round(bullet));
        meleeAllow = 0;
        CHECK(flight_detour(bullet, NULL, NULL) == 17 && !g_swing && !meleeHits && !meleeWaves);
        friendAt[9] = .85f;
        *(unsigned*)(bullet + kShotOwnerOff) = 987;
        meleeAllow = 1;
        CHECK(flight_detour(bullet, NULL, NULL) == 17 && !g_swing && meleeHits == 2 && meleeWaves == 1);
        maxAt[11] = 3;
        *(unsigned*)(bullet + kShotOwnerOff) = 123;
        meleeAllow = 0;
        CHECK(flight_detour(bullet, NULL, NULL) == 17 && !g_swing && meleeHits == 2 && meleeWaves == 1);
        *(int*)(image + kWeaponOff) = id;
        gun_init(bullet, NULL, 987, round_type, room, maxAt+9, maxAt+9, maxAt);
        CHECK(g_swingCount == 1);
        *(unsigned*)(bullet + kShotOwnerOff) = 123;
        CHECK(!melee_source(bullet, 0) && !melee_source(bullet, 1));
        *(const char**)(round_type + kTypeName) = "grenade";
        gun_init(bullet, NULL, 123, round_type, room, maxAt+9, maxAt+9, maxAt);
        CHECK(!g_swingCount);
        *(unsigned*)(bullet + kShotOwnerOff) = 123;
        CHECK(!melee_source(bullet, 0));
        guns_clear();
    }
    g_play = NULL;
    g_explode = NULL;
    g_flight = NULL;
    *(void**)(image + kAnimsOff) = NULL;
    memset(bullet, 0, sizeof bullet);
    if (!failed)
        puts("pipe and bat: forward reach, ally crossing, animation, direct and area damage, Max unaffected ok");
}
