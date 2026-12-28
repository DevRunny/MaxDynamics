// Sniper kills in the level: 12 health, 70 damage, 217.56-228.43 Ns.
// Tilt the three rays so the vertical COM speed gives an independent
// measurement of the impulse before gravity or contacts act.
static void check_sniper_head(const wchar_t* path) {
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n[Impulse]\r\nAll=2.5\r\nSniper=1\r\n");
    config_load(path);
    g_weapon = 15;
    static int projectile[3];
    const V rays[] = {{0, -.12f, -1}, {1, .14f, 0}, {-.65f, -.18f, .76f}};
    const float approach[] = {.0128f, .6f, 1.3f};
    const float expected[] = {217.56f, 228.43f, 228.43f};
    for (int i = 0; i < 3; ++i) {
        ragdoll_drop_all();
        Actor& a = g_actor[15];
        g_boss = i == 1 ? &a : nullptr;
        float pos[64][3], world[64][12], home[12];
        stance_positions(kStances[0], pos);
        skeleton_world(pos, world);
        set_pose(a, world);
        a.alive_dead = false;
        a.target = true;
        V dir = unit(rays[i]), flat = unit({dir.x, 0, dir.z});
        V previous = flat * (approach[i] * .02f);
        placement_at(0, previous.x, kFloor, previous.z, home);
        memcpy(a.top, home, sizeof home);
        ragdoll_observe(&a);
        draw(15, home);
        ragdoll_advance(.02f);
        placement_at(0, 0, kFloor, 0, home);
        draw(15, home);

        V head = at_node(pos, "Head") + V{0, kFloor, 0};
        V hips = at_node(pos, "Pelvis") + V{0, kFloor, 0};
        V aim = head + cross(flat, {0, 1, 0}) * .045f - V{0, .02f, 0};
        float from[] = {aim.x - dir.x, aim.y - dir.y, aim.z - dir.z};
        float to[] = {aim.x + dir.x, aim.y + dir.y, aim.z + dir.z};
        float incoming[] = {dir.x, dir.y, dir.z};
        policy_flight_begin(&projectile[i], from, 1, 0, incoming);
        RagdollState first{}, state{};
        check(policy_on_bullet(&a, game_player(), 0, 12, 70, 0, "Head") &&
            ragdoll_reacting(&a) && ragdoll_state(&a, &first) && first.built,
            "sniper head shot enters the live rig before death");
        a.alive_dead = true;
        policy_on_death(&a);
        policy_flight_end(from, to);
        check(ragdoll_has(&a) && !ragdoll_reacting(&a) && ragdoll_state(&a, &state) &&
            fabsf(state.max_speed - first.max_speed) < .001f &&
            fabsf(state.vertical_speed - first.vertical_speed) < .001f,
            "sniper death and projectile exit retain the same single impulse");
        const float impulse = state.vertical_speed * 76.2f / dir.y; // all 15 parts

        // The rendered neck and head keep their local offsets. Measure
        // the skull axis relative to the neck and track the pelvis against
        // the head, so a rigid translation or a normal fall is allowed.
        float gap = 0, angle = 0, early = 0, lead = 0, drop = 0;
        for (int frame = 1; frame <= frames(.18f); ++frame) {
            ragdoll_advance(1 / g_fps);
            draw(15, home);
            check(ragdoll_state(&a, &state) && state.built, "sniper body survives the first frames");
            float h[12], neck[12];
            world_of(a, node_index("Head"), h);
            world_of(a, node_index("Neck"), neck);
            V headUp = unit({-h[6], -h[7], -h[8]});
            V neckUp = unit({-neck[6], -neck[7], -neck[8]});
            float bend = acosf(fminf(1, fmaxf(-1, dot(headUp, neckUp)))) * 57.29578f;
            V moved = V{h[9], h[10], h[11]} - head;
            V pelvis = V{state.pelvis[0], state.pelvis[1], state.pelvis[2]} - hips;
            lead = fmaxf(lead, dot(pelvis - moved, flat));
            drop = fmaxf(drop, pelvis.y - moved.y);
            gap = fmaxf(gap, state.max_gap);
            angle = fmaxf(angle, bend);
            if (frame <= frames(.06f))
                early = fmaxf(early, bend);
        }
        printf("sniper head %d: impulse %.2f Ns, initial peak %.2f m/s, neck 60/180 ms %.1f/%.1f deg, "
            "head drop %.1f mm, pelvis lead %.1f mm, joint gap %.1f mm\n",
            i, impulse, first.max_speed, early, angle, drop * 1000, lead * 1000, gap * 1000);
        check(fabsf(impulse - expected[i]) < .5f, "sniper head shot preserves the full measured impulse");
        check(first.max_speed < 5.2f, "sniper impulse does not launch a single body part");
        check(early < 45 && angle < 65 && gap < .025f, "sniper shot does not snap or separate the neck");
        check(drop < .10f && lead < .15f, "sniper shot does not fold the head down or drive the hips ahead");
    }
    g_boss = nullptr;
}

// Exercise the real path from the incoming projectile to the live rig and
// through the death callback, before the next physics step can hide a kick.
static void check_reaction_policy(const wchar_t* path) {
    void* player = g_test_player;
    int weapon = g_weapon;
    bool level = g_level_on;
    auto living = [](int slot) -> Actor& {
        Actor& a = g_actor[slot];
        make_actor(a);
        a.alive_dead = false;
        a.target = true;
        placement_at(0, 0, kFloor, 0, a.top);
        return a;
    };
    ragdoll_drop_all();
    g_level_on = true;
    g_test_player = &living(19);
    g_weapon = 3;
    Actor& control = living(20);
    write_ini(path, "");
    config_load(path);
    check(!config_enemy_reactions() &&
        !policy_on_bullet(&control, game_player(), 0, 100, 8, 0, "Torso") && !ragdoll_reacting(&control),
        "old files leave living enemies under game control");
    write_ini(path, "[EnemyReactions]\r\nEnabled=2\r\n");
    config_load(path);
    check(!config_enemy_reactions(), "only Enabled=1 opts in to bullet reactions");
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n");
    config_load(path);
    check(config_enemy_reactions() && !config_weapon_physics() && !config_active_ragdoll() && !config_knockdown(),
        "enemy bullet reactions can run independently");
    check(!policy_on_bullet(game_player(), &control, 0, 90, 8, 0, "Torso") &&
        !policy_on_bullet(&control, game_player(), 0, 90, 0, 0, "Torso") &&
        !policy_on_bullet(&control, game_player(), 0, 90, 9, 2, "Torso") &&
        !ragdoll_reacting(&control) && !ragdoll_reacting(game_player()),
        "player, zero damage and fire are outside enemy bullet reactions");

    static int projectile[8];
    const float incoming[3] = {0, 0, -1};
    // On the 29-node enemy model the upper jacket joint sits near the
    // collar. Reports from clothing must not turn a torso hit into a head shot.
    for (int i = 0; i < 2; ++i) {
        Actor& clothed = living(16 + i);
        float from[] = {0, kFloor + (i ? 1.5f : 0.9f), 1};
        policy_flight_begin(&projectile[6 + i], from, 1, 0, incoming);
        ReactionState panel{};
        check(policy_on_bullet(&clothed, game_player(), 0, 12, 5, 0, i ? "JBack" : "Belt") &&
            ragdoll_reaction_state(&clothed, &panel) && panel.wound == (i ? kTorso : kPelvis),
            "map a jacket or belt to the body even without a separately simulated clothing bone");
        policy_flight_end(from, nullptr);
        ragdoll_drop_all();
    }
    // Both arms are occupied. The entry point on the right of the chest,
    // not the torso pivot or the camera, should select the right hand.
    Actor& pair = living(18);
    g_weapon = 4;
    float chest[3] = {.11f, kFloor + 1.28f, 1};
    policy_flight_begin(&projectile[3], chest, 1, 0, incoming);
    check(policy_on_bullet(&pair, game_player(), 0, 100, 8, 1, "Torso"),
        "right chest takes a hit from a known flight");
    policy_flight_end(chest, nullptr);
    ragdoll_advance(.034f);
    ReactionState wound{};
    check(ragdoll_reaction_state(&pair, &wound) && wound.wound == kTorso && wound.hand == kHandR,
        "the shot ray locates a wound to the right of the torso bone");
    // Each pellet has its own flight and physical impulse. Only the wound
    // priority combines close pellets from the same shotgun discharge.
    float hip[3] = {0, kFloor + .94f, 1};
    for (int i = 0; i < 2; ++i) {
        g_weapon = 7;
        policy_flight_begin(&projectile[4 + i], hip, 1, 0, incoming);
        policy_on_bullet(&pair, game_player(), 0, 92 - 5.f * i, 5, 0, "Pelvis");
        policy_flight_end(hip, nullptr);
        check(ragdoll_reaction_state(&pair, &wound) && wound.wound == (i ? kPelvis : kTorso),
            "only the heavier wound changes the guard");
    }

    for (int i = 0; i < 3; ++i) {
        ragdoll_drop_all();
        Actor& enemy = living(21 + i);
        bool head = i == 1, noPush = i == 2;
        const char* bone = head ? "Head" : "Torso";
        float from[3] = {.035f, kFloor + (head ? 1.59f : 1.12f), 1.0f};
        float to[3] = {from[0], from[1], -.5f};
        if (noPush) {
            write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n[Impulse]\r\nBeretta=0\r\n");
            config_load(path);
        }
        g_weapon = 3;
        policy_flight_begin(&projectile[i], from, 1, 0, incoming);
        // A switch after launch must neither change a fatal bullet into a
        // grenade nor override Beretta=0 with the Desert Eagle's strength.
        g_weapon = head ? 13 : 5;
        check(policy_on_bullet(&enemy, game_player(), 0, 8, 9, 0, bone) && ragdoll_reacting(&enemy) &&
            !ragdoll_has(&enemy) && !ragdoll_downed(&enemy), "impact takes over the living opponent");
        RagdollState first{}, again{}, after{};
        check(ragdoll_state(&enemy, &first) && first.built &&
            (noPush ? first.max_speed < .001f : first.max_speed > .01f),
            "launch weapon determines the impulse, including zero push");
        check(!policy_on_bullet(&enemy, game_player(), 0, 8, 9, 0, bone) &&
            ragdoll_state(&enemy, &again) && fabsf(first.max_speed - again.max_speed) < .001f,
            "duplicate CharacterHit does not add another impulse");
        if (!head) {
            ReactionState live{};
            check(ragdoll_reaction_state(&enemy, &live) && live.wound == kTorso,
                "abdominal hit records a wound independently of impulse strength");
        }
        int sprays = g_sprays;
        if (!noPush) {
            enemy.alive_dead = true;
            policy_on_death(&enemy);
            ReactionState state{};
            bool resisting = ragdoll_reaction_state(&enemy, &state) && state.dying;
            check(ragdoll_has(&enemy) && !ragdoll_reacting(&enemy) && resisting == !head,
                "abdominal death can finish a step, a head shot releases the motors");
        }
        policy_flight_end(from, to);
        check(g_sprays == sprays && ragdoll_state(&enemy, &after) &&
            fabsf(first.max_speed - after.max_speed) < .001f &&
            fabsf(first.vertical_speed - after.vertical_speed) < .001f,
            "neither death nor the end of the projectile path repeats a consumed bullet");
    }
    // A boss can die during the interval between flinches. The shot
    // still belongs to the gun fired before the player switched weapons.
    ragdoll_drop_all();
    Actor& boss = living(14);
    g_boss = &boss;
    check(ragdoll_react(&boss, kTorso, nullptr, incoming, 10, 5, 3), "initial boss flinch");
    for (int j = 0; j < frames(.4f); ++j)
        ragdoll_advance(1.0f / g_fps);
    static int fatal;
    g_weapon = 5;
    policy_flight_begin(&fatal, chest, 1, 0, incoming);
    g_weapon = 13;
    check(policy_on_bullet(&boss, game_player(), 0, 5, 10, 0, "JBack") && !ragdoll_reacting(&boss),
        "a hit in the boss cooldown does not start a second flinch");
    boss.alive_dead = true;
    policy_on_death(&boss);
    policy_flight_end(chest, nullptr);
    RagdollState killed{};
    check(ragdoll_has(&boss) && ragdoll_state(&boss, &killed) && killed.max_speed > .1f,
        "the lethal shot during the boss cooldown keeps its impulse");
    g_boss = nullptr;

    // Same rifle, damage and impact point. Only the user's impulse
    // setting changes whether the trunk can finish its movement.
    static int rifle[2];
    for (int weak : {0, 1}) {
        ragdoll_drop_all();
        write_ini(path, weak ? "[EnemyReactions]\r\nEnabled=1\r\n[Impulse]\r\nAll=2.5\r\nSniper=.25\r\n" :
                              "[EnemyReactions]\r\nEnabled=1\r\n[Impulse]\r\nAll=2.5\r\nSniper=1\r\n");
        config_load(path);
        g_weapon = 15;
        Actor& victim = living(15);
        policy_flight_begin(&rifle[weak], chest, 1, 0, incoming);
        check(policy_on_bullet(&victim, game_player(), 0, 12, 70, 0, "Torso"),
            "sniper trunk hit enters the physical reaction");
        RagdollState original{};
        ragdoll_state(&victim, &original);
        victim.alive_dead = true;
        policy_on_death(&victim);
        policy_flight_end(chest, nullptr);
        ReactionState dying{};
        check(!!ragdoll_reaction_state(&victim, &dying) == weak && (!weak || (dying.dying && !dying.firing)),
            "effective sniper impulse determines immediate release or follow-through");
        check(ragdoll_state(&victim, &killed) && fabsf(original.max_speed - killed.max_speed) < .001f,
            "a fatal rifle shot to the trunk is applied once");
    }
    check_sniper_head(path);
    ragdoll_drop_all();
    g_test_player = player;
    g_weapon = weapon;
    g_level_on = level;
    write_ini(path, "");
    config_load(path);
    printf("enemy bullet policy checked at %.0f FPS\n", g_fps);
}
