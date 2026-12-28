// The engine creates a real item after the death notification. Test its
// physics here. Inventory and the engine object pool are in weapon_test.c.
static void check_grip(const wchar_t* path) {
    bool level = g_level_on, quiet = g_quiet;
    int saved = g_weapon;
    g_quiet = g_level_on = true;
    float dt = 1.f / g_fps;
    float direction[3] = {0, 0, -1}, speed[3] = {0, 0, 5};
    float pose[12], out[12], player[3] = {0, kFloor, 0};
    Actor& a = g_actor[1];
    auto death = [&](int id, int wound = -1, int part = kTorso, float force = 16.f) {
        ragdoll_drop_all();
        upright(a);
        g_weapon = id;
        if (wound >= 0)
            check(ragdoll_react(&a, wound, nullptr, direction, 0, 11, 3), "wound before the fatal round");
        check(ragdoll_react(&a, part, nullptr, direction, force, 9, 3), "grip test hit");
        a.alive_dead = true;
        check(ragdoll_spawn(&a, 0), "immediate death before the item is created");
        float home[12];
        memcpy(home, a.top, sizeof home);
        draw(1, home);
    };
    auto drop = [&](int side = 0, float offset = 0.f, float yaw = 0.f) {
        float hand[12];
        check(ragdoll_bone(&a, side ? "Hand-L" : "Hand-R", nullptr, hand), "read the physical wrist");
        placement_at(yaw, hand[9] + offset, hand[10], hand[11], pose);
        check(weapon_spawn(side, weapon_single(g_weapon), pose, speed, &a), "single physical death drop");
        return weapon_grip(side, &a, g_weapon, side) != 0;
    };
    auto advance = [&](float seconds) {
        for (int j = 0; j < frames(seconds); ++j)
            reaction_frame(1, dt);
    };
    write_ini(path, "[WeaponPhysics]\r\nEnabled=1\r\n[EnemyReactions]\r\nEnabled=1\r\n");
    config_load(path);
    for (int id : {3, 5, 6, 7, 8, 10, 11, 14, 15}) {
        death(id);
        check(drop() && weapon_gripped(0) && !weapon_grounded(0), "real item follows the hand");
        check(!weapon_grip(0, &a, id, 0), "a second request cannot restart the grip");
        advance(.09f);
        check(weapon_gripped(0) && weapon_pose(0, out) && dist(out + 9, pose + 9) < .24f,
            "weak grip replaces the native ejection impulse");
        check(weapon_reach(0, 0, player, player) <= 1, "Max can reach a held death drop");
        advance(.38f);
        check(!weapon_gripped(0) && weapon_pose(0, out) && !weapon_grip(0, &a, id, 0),
            "relaxation releases the same item once");
    }

    for (int pair : {4, 9}) {
        death(pair);
        check(drop(0) && drop(1), "both pistols are still held when the menu opens");
        check(config_menu_set(MENU_HOLD, 0) && !config_hold_weapon_on_death(), "turn off death grip");
        weapon_release_grips();
        check(!weapon_gripped(0) && !weapon_gripped(1) && weapon_pose(0, out) && weapon_pose(1, out),
            "disabling the grip frees both hands and preserves both items");
        check(config_menu_set(MENU_HOLD, 1) && !weapon_grip(0, &a, pair, 0),
            "turning grip back on cannot retrieve a released pistol");
        for (int wound : {-1, int(kHandR), int(kHandL)}) {
            death(pair, wound);
            check(drop(0) == (wound != kHandR) && drop(1) == (wound != kHandL),
                "each pistol has its own grip");
            weapon_release(0);
            weapon_remove(0);
            check(!weapon_pose(0, out) && weapon_pose(1, out) && weapon_gripped(1) == (wound != kHandL),
                "collecting one gun leaves the other untouched");
        }
        for (int side : {0, 1}) {
            death(pair);
            check(drop(0) && drop(1), "both hands holding before the follow-up shot");
            ragdoll_corpse_hit(&a, side ? kHandL : kHandR, direction, 2.f);
            advance(.04f);
            check(!weapon_gripped(side) && weapon_gripped(1 - side) &&
                weapon_pose(side, out) && weapon_pose(1 - side, out),
                "a weak follow-up hit releases just the wounded hand and keeps both guns");
        }
    }
    death(7, kHandR);
    check(!drop(), "a wounded trigger hand drops the shotgun");
    death(4, -1, kHandL);
    check(drop(0) && !drop(1), "fatal wound to the left hand leaves the right pistol briefly held");
    advance(.4f);
    check(!weapon_gripped(0), "the good hand relaxes without restoring balance");
    // Aim along the line from this model's right hand to its left.
    death(7);
    check(drop(0, 0, -1.81f), "shotgun with the fore-end supported");
    advance(.14f);
    check(weapon_gripped(0) && weapon_pose(0, out), "both hands carry the load");
    float supported = out[7];
    death(7, kHandL);
    check(drop(0, 0, -1.81f), "a lost fore-end still allows a right hand grip");
    advance(.14f);
    check(weapon_gripped(0) && weapon_pose(0, out) && out[7] < -.045f && out[7] < supported - .04f,
        "the unsupported barrel pitches down under its weight");

    for (int wound : {-1, int(kLoArmR), int(kUpArmR)}) {
        death(3, wound);
        check(drop(), "a wounded arm can still begin a grip");
        advance(.23f);
        check(weapon_gripped(0) == (wound < 0), "an injured shoulder or forearm weakens the grip earlier");
    }
    death(3);
    check(drop(), "hold until the pickup frame");
    for (int j = 0; j < frames(.5f) && weapon_gripped(0); ++j)
        reaction_frame(1, dt);
    check(!weapon_gripped(0) && weapon_reach(0, 0, player, player) <= 1,
        "pickup remains possible on the exact step of release");
    weapon_release(0);
    weapon_remove(0);
    check(!weapon_pose(0, out) && weapon_reach(0, 0, player, player) > 1, "no second pickup after release");

    g_wall_z = -.27f;
    death(7);
    float towardWall[] = {0, 0, -3.f};
    ragdoll_moving(&a, towardWall);
    check(drop(), "grip starts just before a wall impact");
    advance(.08f);
    check(!weapon_gripped(0) && weapon_pose(0, out) && out[11] > g_wall_z,
        "a hard collision with the wall breaks the grip");
    g_wall_z = 0;

    death(3);
    check(drop(), "held pistol before another bullet");
    float from[] = {pose[9] - 1.f, pose[10], pose[11]}, to[] = {pose[9] + 1.f, pose[10], pose[11]};
    check(weapon_strike(from, to, 4.7f) == 0 && !weapon_gripped(0), "direct hit tears a pistol free");
    advance(.08f);
    check(weapon_pose(0, out) && out[9] > pose[9] + .1f, "the release keeps the bullet impulse");
    death(3);
    check(drop(), "held pistol before corpse removal");
    a.alive_dead = false;
    ragdoll_advance(dt);
    check(!weapon_gripped(0) && weapon_pose(0, out), "gun outlives a removed corpse");
    ragdoll_drop_all();
    check(!weapon_pose(0, out) && !weapon_gripped(0), "reset frees both the item and its grip");

    death(3);
    advance(.25f);
    check(!drop(), "late items never rewind to the wrist");
    death(3);
    check(!drop(0, .6f), "distant item never snaps back");
    death(3, -1, kHead);
    check(!drop(), "head shot has no grip");
    death(3, -1, kTorso, 80.f);
    check(!drop(), "heavy impact has no grip");
    for (int id : {1, 2, 12, 13}) {
        death(id);
        check(!drop(), "no hold for melee or thrown weapons");
    }
    g_level_on = false;
    death(3);
    check(!drop() && !weapon_supported(0), "no attachment to an item waiting for its floor");
    g_level_on = true;
    weapon_collect_level();
    advance(.08f);
    check(weapon_supported(0) && weapon_pose(0, out) && out[11] > pose[11] + .15f && out[11] < pose[11] + .6f,
        "a late floor launches the loose item once");

    write_ini(path, "[WeaponPhysics]\r\nEnabled=1\r\n[EnemyReactions]\r\nEnabled=1\r\nFatalReactions=0\r\n");
    config_load(path);
    death(3);
    check(drop(), "hold remains available with the old fatal motion");
    write_ini(path, "[WeaponPhysics]\r\nEnabled=1\r\nHoldWeaponOnDeath=0\r\n[EnemyReactions]\r\nEnabled=1\r\n");
    config_load(path);
    death(3);
    check(!drop() && weapon_pose(0, out), "disabled grip keeps the normal drop");
    ragdoll_drop_all();
    g_weapon = saved;
    g_quiet = quiet;
    g_level_on = level;
    printf("death grips and releases checked at %.0f FPS\n", g_fps);
}
