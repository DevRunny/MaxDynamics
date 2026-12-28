static void boss_toggle_disarm(int value) {
    CHECK(config_menu_set(MENU_BOSS_DISARM, (float)value));
    game_menu_changed(MENU_BOSS_DISARM);
    CHECK(g_weapon_enabled && config_boss_disarm() == value && !config_boss_falls());
}

static void boss_disarm_test(void) {
    const int ready = g_ready.weapons;
    g_ready.weapons = 1;
    boss_toggle_disarm(1);

    // Disabling the option ends a boss's partial grip loss, even without
    // a physics frame between the two clicks. An ordinary enemy keeps it.
    for (int boss = 0; boss <= 1; ++boss) {
        enemy_scene(5);
        if (boss)
            *(const char**)(skin + kSkinName) = "finito_brother";
        hit_arm("LoArm-R", 4, 0);
        CHECK(!g_gun_count);
        boss_toggle_disarm(0);
        if (boss)
            hit_arm("Hand-R", 9, 0);
        CHECK(!g_gun_count);
        boss_toggle_disarm(1);
        hit_arm("LoArm-R", 4, 0);
        CHECK(g_gun_count == !boss);
        if (boss)
            hit_arm("LoArm-R", 4, 0);
        CHECK(g_gun_count == 1 && g_drop[0].ammo == 3 && !game_weapon_id(actor));
    }

    enemy_scene(4);
    *(const char**)(skin + kSkinName) = "lupino_jack";
    hit_arm("Hand-L", 5, 0);
    CHECK(g_gun_count == 1 && g_drop[0].ammo == 7 && g_drop[0].hand == 1 && !g_drop[0].recover);
    CHECK(game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 3 && *(int*)pocket[3] == 22);

    // With reactions off, a named hand wound still damages the hand.
    // The barrel and a direct gun hit remain valid disarm targets.
    CHECK(config_menu_set(MENU_ENEMIES, 0) && config_boss_disarm());
    enemy_scene(3);
    *(const char**)(skin + kSkinName) = "bb";
    hit_arm("Hand-R", 9, 0);
    CHECK(!g_gun_count && game_weapon_id(actor) == 3);
    hit_arm("Gun", 9, 0);
    CHECK(g_gun_count == 1 && !game_weapon_id(actor));
    enemy_scene(3);
    *(const char**)(skin + kSkinName) = "bb";
    guns_actor(actor);
    float relative[12], from[] = {-1, 1.26f, .18f}, to[] = {1, 1.26f, .18f}, way[] = {1, 0, 0};
    rooms_identity(relative);
    relative[10] = 1.2f - kStands;
    gun_mount(actor, "Gun", (float*)(actor + kPlaceOff), relative);
    gun_ray_begin(bullet, NULL, 1, from, way);
    gun_ray_end(bullet, from, to, 1);
    CHECK(g_gun_count == 1 && !game_weapon_id(actor) && g_drop[0].ammo == 3);
    CHECK(config_menu_set(MENU_ENEMIES, 1));

    PlayFn play = g_play;
    ParseActorMessageFn parse = g_parse_actor;
    DispatchMessageFn send = g_send_pickup;
    ThisFn release = g_free_pickup;
    g_play = melee_capture;
    g_parse_actor = parse_actor_command;
    g_send_pickup = send_actor_command;
    g_free_pickup = free_actor_command;

    // A script can empty or holster the weapon, even with disarm on.
    for (int holster = 0; holster <= 1; ++holster) {
        fallback_scene(5);
        *(const char**)(skin + kSkinName) = "gognitti_vinnie";
        *(int*)pocket[5] = 0;
        gun_load_clip(arsenal, 0, 0);
        fallback_frames(1, 0);
        if (holster)
            CHECK(gun_equip(actor, 0));
        fallback_frames(kFallbackFrames, 0);
        CHECK(!gun_lookup(123)->lostWeapon && game_weapon_id(actor) == (holster ? 0 : 5));
    }

    // Even at point-blank range a spare keeps the boss's own combat AI.
    fallback_scene(5);
    *(const char**)(skin + kSkinName) = "muerte_rico";
    *(float*)(image + kPlaceOff + 44) = -1;
    flags[7] = 1;
    *(int*)pocket[7] = 6;
    hit_arm("Gun", 9, 0);
    CHECK(game_weapon_id(actor) == 7 && gun_clip(arsenal, 0) == 6 && !g_drop[0].recover);
    CHECK(!gun_lookup(123)->lostWeapon && !ai_sent);

    for (int lost = 0; lost <= 1; ++lost) {
        fallback_scene(3);
        *(const char**)(skin + kSkinName) = "bb";
        *(float*)(image + kPlaceOff + 44) = -1.5f;
        *(int*)pocket[3] = 0;
        pocket[3][kInfiniteAmmo] = 1;
        hit_arm("Gun", 9, 0);
        struct GunOwner* o = gun_lookup(123);
        CHECK(o && o->disarmed == kBossDisarmed && !o->closeDisarm && g_drop[0].recover);
        // A later click only controls new disarms.
        boss_toggle_disarm(0);
        if (!lost) {
            int before = consumed;
            for (int i = 0; i < 240 && g_gun_count; ++i) {
                guns_actor(actor);
                fallback_play();
                ragdoll_advance(1.f / 60);
                CHECK(gun_in_flight(flying));
                guns_frame(1.f / 60);
                CHECK(!ai_sent && o->motion != kGunRoll);
            }
            CHECK(!g_gun_count && consumed == before + 1 && !o->lostWeapon && !o->pursuit);
            CHECK(game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 3);
            CHECK(!*(int*)pocket[3] && pocket[3][kInfiniteAmmo]);
        } else {
            // Once the last gun is gone the boss still has a melee attack.
            gun_forget(0);
            expect_melee();
            int temporary = game_weapon_id(actor);
            CHECK(!o->pursuit && !o->lostWeapon);
            // A later scripted rearm keeps that script in control.
            flags[5] = 1;
            *(int*)pocket[5] = 6;
            CHECK(gun_equip(actor, 5));
            fallback_frames(kFallbackFrames, 1);
            CHECK(game_weapon_id(actor) == 5 && !o->pursuit && !o->lostWeapon);
            CHECK(!flags[temporary] && !pocket[temporary][kInfiniteAmmo]);
        }
        boss_toggle_disarm(1);
    }
    guns_clear();
    boss_toggle_disarm(0);
    g_ready.weapons = ready;
    g_play = play;
    g_parse_actor = parse;
    g_send_pickup = send;
    g_free_pickup = release;
    if (!failed)
        puts("boss grip reset, paired guns, close spare, pickup, melee and scripted rearm ok");
}
