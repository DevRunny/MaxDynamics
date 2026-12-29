static void __fastcall cab_fire(void* sys, void* edx, void* msg, unsigned owner, void* here, const float* from,
                                const float* at, const float* axes, void* extra) {
    CHECK(owner == 123 && !g_request);
    ++*(int*)extra;
}

static void cab_weapon_test(void) {
    static const char* const names[] = {
        "::10_Containers1::truck01::enemy01", "::11_Containers2::truck01::enemy01", "::cr::ride::enemy02"
    };
    unsigned char table[124 * kCharacterStride] = {0}, *entry = table + 123 * kCharacterStride;
    float from[3] = {0, 1.2f, -1}, way[3] = {0, 0, 1}, pose[12];
    *(void**)(image + kCharacterTable) = table;
    *(unsigned*)(image + kCharacterCapacity) = 124;
    *(void**)entry = actor;
    entry[kCharacterOccupied] = 1;
    for (int i = 0; i < CAB_COUNT; ++i) {
        *(const char**)(entry + kCharacterName) = names[i];
        enemy_scene(i ? 7 : 4);
        CHECK(scripted_driver(actor) && !guns_actor(actor));
        struct GunOwner* o = gun_lookup(123);
        CHECK(o && o->actor == actor);
        if (!i) {
            // The first driver keeps his right Beretta and its own magazine.
            gun_ray_begin(bullet, NULL, 1, from, way);
            gun_arm_wound(actor, image, "Hand-L", 5);
            CHECK(g_gun_count == 1 && g_drop[0].hand == 1 && g_drop[0].ammo == 7);
            CHECK(!g_drop[0].recover && game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 3);
            gun_forget(0);
        } else {
            // The native crouch-and-shoot script can fire during a reaction.
            unsigned char msg[0x60] = {0};
            int calls = 0;
            *(void**)msg = image + kCreateMessageVtableRva;
            strcpy_s((char*)msg + kCreateName, 28, "bullet_shotgun_straight");
            rooms_identity(pose);
            firing_mask = 0;
            g_gun_create = cab_fire;
            gun_load_clip(arsenal, 0, 2);
            gun_create(system_object, NULL, msg, 123, room, from, from, pose, &calls);
            g_gun_create = fake_create;
            firing_mask = -1;
            CHECK(calls == 1);
            // A spare must not trigger our draw animation or root correction.
            flags[5] = 1;
            *(int*)pocket[5] = 6;
        }
        gun_ray_begin(bullet, NULL, 1, from, way);
        CHECK(gun_hit(actor, image, "Gun"));
        CHECK(g_gun_count == 1 && weapon_pose(0, pose) && !g_drop[0].recover);
        CHECK(g_drop[0].ammo == (i ? 2 : 3) && g_drop[0].id == (i ? 7 : 3));
        CHECK(!game_weapon_id(actor) && !g_unarmed && !g_queued_draws);
        CHECK(o && !o->lostWeapon && !o->pursuit && !o->unarmedAnims && !o->roll.serial);
        // A missing drop must not start a search or a melee fallback.
        gun_forget(0);
        for (int frame = 0; frame < 90; ++frame) {
            CHECK(!guns_actor(actor));
            guns_frame(1.f / 60.f);
        }
        CHECK(!game_weapon_id(actor) && !flags[kPipe] && !flags[kBat] && !g_unarmed);
    }

    // Running dry and reusing a character slot are independent of disarming.
    for (int guard = 0; guard < 2; ++guard) {
        *(const char**)(entry + kCharacterName) = guard ? "::11_Containers2::enemy02" : names[1];
        enemy_scene(7);
        struct GunOwner* o = gun_record(actor);
        gun_load_clip(arsenal, 0, 0);
        *(int*)pocket[7] = 0;
        guns_actor(actor);
        guns_frame(.5f);
        CHECK(o && o->lostWeapon == (guard ? 7 : 0) && g_unarmed == guard);
    }
    *(void**)(image + kCharacterTable) = NULL;
    *(unsigned*)(image + kCharacterCapacity) = 0;
    guns_clear();
    if (!failed)
        puts("container cab weapons: disarm, native fire, empty magazines and guard recovery ok");
}
