// One shoot dodge passes an enemy on its way to a wall. Use the same
// frame and draw order as the game, including both Jolt worlds.
static void dive_knock_settings(const wchar_t* path) {
    write_ini(path, "");
    config_load(path);
    ragdoll_apply_settings();
    Actor &player = g_actor[0], &enemy = g_actor[1];
    g_test_player = &player;
    g_quiet = g_level_on = true;
    const float dt = .2f / g_fps;
    auto run = [&](bool impacts, bool motors, bool knock, bool wall, int change = 0) {
        check(config_menu_set(MENU_DODGE, impacts) && config_menu_set(MENU_ACTIVE, motors),
            "set shoot dodge options");
        for (int id : {MENU_KNOCK, MENU_GRENADE_HIT, MENU_BLAST_ENEMIES, MENU_BLAST_PLAYER,
                       MENU_OBJECT_ENEMIES, MENU_OBJECT_PLAYER})
            check(config_menu_set(id, knock), "set knockdown options");
        knock_apply_settings();

        // The hand must reach the wall while the controller stops short.
        dive_stance(player, false);
        player.alive_dead = false;
        player.target = true;
        placement_at(0, 0, kFloor, 0, player.top);
        upright(enemy, 0, 1.4f);
        g_wall_z = wall ? 2.f : 0;
        float at[] = {0, kFloor + .975f, 0}, shift[3];
        dive_animation(&player, 28, 28);
        if (knock) {
            ragdoll_rise_animation(&player, 28);
            knock_animation(&player, 28);
        }
        bool rebound = false, driven = false, down = false, both = false;
        for (int frame = 0; frame * dt < .55f; ++frame) {
            if (frame == 2 && change)
                check(config_menu_set(change, !config_menu_get(change)), "toggle a setting before impact");
            float target[3], radius;
            if (knock_tracking() && game_knock_target(&enemy, target, &radius))
                knock_candidate(&enemy, target, radius);
            if (frame)
                at[2] = fminf(wall ? 1.52f : 5.f, at[2] + dt * 5);
            if (dive_active() && dive_frame(&player, at, dt, 1, shift)) {
                at[2] += shift[2];
                rebound |= shift[2] < 0;
            }
            if (knock) knock_frame(&player, at, dt);
            ragdoll_advance(dt);
            placement_at(0, 0, kFloor, at[2], player.top);
            for (Actor* actor : {&player, &enemy}) {
                float placement[12];
                memcpy(placement, actor->top, sizeof placement);
                if (knock) {
                    ragdoll_record_rise(actor->top);
                    knock_draw(actor->top, placement);
                }
                ragdoll_place(actor->top, placement);
                dive_draw(actor->top, placement);
                dive_remove(actor->top);
            }
            down |= ragdoll_downed(&enemy) != 0;
            driven |= active::running();
            both |= active::running() && ragdoll_downed(&enemy);
        }
        check(down == knock && !ragdoll_downed(&player), "body contact only knocks down the enemy");
        check(rebound == (wall && impacts), "wall rebound follows shoot dodge impacts");
        check(driven == (wall && impacts && motors), "only a wall hit starts the player's active ragdoll");
        check(both == (wall && impacts && motors && knock), "player motors and enemy fall run together");
        dive_reset();
        knock_reset();
        ragdoll_drop_all();
    };
    for (int mask = 0; mask < 8; ++mask)
        run(mask & 1, mask & 2, mask & 4, true);
    run(true, true, true, false);
    // Pausing to change an option does not change the ongoing dive.
    for (bool on : {true, false}) {
        run(true, on, true, true, MENU_ACTIVE);
        run(on, true, true, true, MENU_DODGE);
    }
    g_test_player = &g_player_object;
    g_wall_z = 0;
    printf("Shoot dodge settings: 8 wall combinations, enemy contact in open space, 4 mid-dive changes\n");
}
