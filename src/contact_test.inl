// Run these scenes without the game's renderer. A panel moves in the
// same level coordinates as the drawn actors and the cached world.
static void check_contacts(const wchar_t* path) {
    bool level = g_level_on, quiet = g_quiet;
    int weapon = g_weapon;
    g_level_on = g_quiet = true;
    g_weapon = 3;
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n[Knockdown]\r\nEnabled=1\r\n"
                    "[Bosses]\r\nBulletKnockdowns=0\r\n");
    config_load(path);
    float dt = 1.0f / g_fps;
    Actor& a = g_actor[1];
    RagdollState body{};
    ReactionState reaction{};
    auto panel = [&](float angle, float x, float z) {
        testDoor.key = &testDoor;
        testDoor.half[0] = .68f;
        testDoor.half[1] = 1.12f;
        testDoor.half[2] = .025f;
        placement_at(angle, x, kFloor + 1.13f, z, testDoor.world);
    };
    auto start = [&](bool dead, float x, float z, float yaw = 0.f) {
        ragdoll_drop_all();
        upright(a, x, z);
        placement_at(yaw, x, kFloor, z, a.top);
        a.alive_dead = dead;
        if (dead)
            check(ragdoll_spawn(&a, 0), "physical corpse near a doorway");
        else
            ragdoll_observe(&a);
        float home[12];
        memcpy(home, a.top, sizeof home);
        draw(1, home);
        reaction_frame(1, dt);
    };

    // Swing about a hinge rather than translating the entire box. One
    // target lies in the arc, another stands beyond the free edge.
    for (int scene : {0, 1, 2, 3}) {
        bool outside = scene == 1;
        // Same sweep from a script or towards the opener cannot take
        // over a standing enemy, even if his chest intersects the leaf.
        testDoor.playerPush = scene == 2 ? 0 : scene == 3 ? -1 : 1;
        auto swing = [&](float angle) {
            panel(-angle, .68f * cosf(angle), .68f * sinf(angle));
        };
        swing(0);
        start(false, outside ? 1.90f : .91f, .43f);
        bool active = false;
        float shift = 0;
        for (int j = 0; j < frames(.72f); ++j) {
            if (!ragdoll_reacting(&a) && !ragdoll_downed(&a))
                ragdoll_observe(&a);
            swing(fminf(1.48f, (j + 1) * dt * 3.2f));
            reaction_frame(1, dt);
            if (ragdoll_reaction_state(&a, &reaction)) {
                active = true;
                check(reaction.wound == -1, "door contact inflicts no wound");
            }
            if (ragdoll_state(&a, &body))
                shift = fmaxf(shift, body.pelvis[2] - .43f);
        }
        printf("swinging door at %.0f FPS, player push %d beyond jamb %d active %d max push %.3f m\n",
               g_fps, testDoor.playerPush, outside, active, shift);
        check(scene ? !active && !ragdoll_downed(&a) : active && shift > .12f,
              "only Max opening a door away from him can push an enemy inside its sweep");
    }

    testDoor.playerPush = 1;
    panel(0, 0, 0);
    start(false, .90f, .03f);
    for (int j = 1; j <= frames(.25f); ++j) {
        panel(0, 1.2f * dt * j, .001f * dt * j);
        ragdoll_observe(&a);
        reaction_frame(1, dt);
        check(!ragdoll_reacting(&a) && !ragdoll_downed(&a), "a sideways slide is not a shove by Max");
    }

    // Part2_Level2b. Max can open the same leaf in either direction.
    // A closed leaf may hide the target until it is already moving.
    for (float sign : {-1.f, 1.f}) {
        auto port = [&](float t) {
            float angle = sign * 1.57079633f * fminf(1, t / .6f);
            panel(-angle, .75f * cosf(angle), .75f * sinf(angle));
            testDoor.world[10] = kFloor + 1.25f;
            testDoor.half[0] = .75f;
            testDoor.half[1] = 1.25f;
            testDoor.half[2] = .03125f;
        };
        ragdoll_drop_all();
        testDoor.playerPush = (int)sign;
        upright(a, 1.1f, sign * .4f);
        hiddenBehindDoor = a.top;
        float shift = 0;
        bool active = false;
        for (int j = 0; j < frames(.72f); ++j) {
            port(j * dt);
            if (!active)
                ragdoll_observe(&a);
            if (active)
                reaction_frame(1, dt);
            else
                ragdoll_advance(dt);
            if (ragdoll_state(&a, &body)) {
                active = true;
                hiddenBehindDoor = nullptr;
                shift = fmaxf(shift, sign * body.pelvis[2] - .4f);
            }
        }
        hiddenBehindDoor = nullptr;
        check(active && shift > .12f, "a port door pushes an enemy before his first draw");
        testDoor.playerPush = 0;
        port(0);
        start(true, 1.05f, sign * .42f, sign > 0 ? 3.14159265f : 0.f);
        for (int j = 0; j < frames(4.f); ++j)
            reaction_frame(1, dt);
        check(ragdoll_state(&a, &body) && !body.awake, "a corpse sleeps in the swing area");
        float x = body.pelvis[0], z = body.pelvis[2];
        bool woke = false;
        for (int j = 1; j <= frames(.6f); ++j) {
            port(j * dt);
            reaction_frame(1, dt);
            if (ragdoll_state(&a, &body))
                woke |= body.awake != 0;
        }
        float travel = hypotf(body.pelvis[0] - x, body.pelvis[2] - z);
        printf("port door %.0f FPS sign %+.0f live push %.3f m corpse %.3f m\n", g_fps, sign, shift, travel);
        check(woke && travel > .18f, "a port door wakes and pushes a resting body");
    }

    // The warehouse door script reverses a blocked step immediately.
    // Both camera samples are identical. Only the engine knows which
    // character blocked the leaf. The other actor must stay standing.
    for (float sign : {-1.f, 1.f}) {
        ragdoll_drop_all();
        Actor& other = g_actor[2];
        upright(a, 1.1f, sign * .38f);
        upright(other, .46f, sign * .38f);
        hiddenBehindDoor = a.top;
        panel(0, .75f, 0);
        testDoor.half[0] = .75f;
        testDoor.half[2] = .03125f;
        testDoor.half[1] = 1.25f;
        testDoor.world[10] = kFloor + 1.25f;
        DoorBlock event{};
        event.actor = &a;
        memcpy(event.accepted, testDoor.world, sizeof event.accepted);
        float angle = sign * 2.6f * dt;
        placement_at(-angle, .75f * cosf(angle), kFloor + 1.25f, .75f * sinf(angle), event.attempted);
        ragdoll_observe(&other);
        ragdoll_advance(dt);
        check(!ragdoll_reacting(&a), "no contact before an actual attempt");
        testDoor.blocked = &event;
        for (int j = 0; j < frames(.25f); ++j)
            ragdoll_advance(dt);
        check(!ragdoll_reacting(&a) && !ragdoll_downed(&a), "a script can retry a blocked door without a fall");
        testDoor.playerPush = (int)sign;
        ragdoll_observe(&other);
        ragdoll_advance(dt);
        testDoor.blocked = nullptr;
        hiddenBehindDoor = nullptr;
        check(ragdoll_reaction_state(&a, &reaction) && reaction.wound == -1 && !ragdoll_reacting(&other),
              "only the reported blocker receives the rejected step");
        for (int j = 0; j < frames(.48f); ++j)
            reaction_frame(1, dt);
        float travel = sign * a.top[11] - .38f;
        printf("reversed door %.0f FPS sign %+.0f controller travel %.3f m\n", g_fps, sign, travel);
        check(travel > .10f && travel < 1.20f, "a rejected step moves the actual controller away from the door");
        for (int j = 0; j < frames(4.f); ++j)
            reaction_frame(1, dt);
        check(!ragdoll_reacting(&a) && !ragdoll_downed(&a), "the enemy can finish getting up");
        upright(a, 1.1f, sign * .38f);
        testDoor.blocked = &event;
        ragdoll_advance(dt);
        check(!ragdoll_reacting(&a) && !ragdoll_downed(&a), "same opening cannot knock down the recovered actor again");
        testDoor.playerPush = 0;
        testDoor.blocked = nullptr;
        ragdoll_advance(dt);
        testDoor.playerPush = (int)sign;
        testDoor.blocked = &event;
        ragdoll_advance(dt);
        check(ragdoll_reacting(&a), "a fresh opening by Max can push the same actor again");
        testDoor.blocked = nullptr;
        testDoor.playerPush = 0;
    }

    // Both sides of the leaf are blocked. The native rollback has no
    // travel. Only the opener can receive the player's counterpressure.
    for (float sign : {-1.f, 1.f}) {
        for (float distance : {.39f, -.39f, 1.1f}) {
            panel(0, .75f, 0);
            start(false, 1.1f, sign * distance);
            Actor& other = g_actor[2];
            upright(other, .40f, sign * .35f);
            ragdoll_observe(&other);
            DoorBlock contact{};
            contact.actor = &a;
            contact.counterSpeed = 1.8f;
            memcpy(contact.accepted, testDoor.world, sizeof contact.accepted);
            memcpy(contact.attempted, testDoor.world, sizeof contact.attempted);
            testDoor.playerPush = (int)sign;
            testDoor.blocked = &contact;
            reaction_frame(1, dt);
            bool touching = distance == .39f;
            check(!!ragdoll_reacting(&a) == touching && !ragdoll_reacting(&other),
                  "counter only the opener touching the opposite side");
            testDoor.blocked = nullptr;
            testDoor.playerPush = 0;
            for (int j = 0; j < frames(.48f); ++j)
                reaction_frame(1, dt);
            float travel = sign * a.top[11] - distance;
            check(touching ? travel > .10f : fabsf(travel) < .001f, "a pinned door can push the opener back");
            if (touching)
                printf("door counter %.0f FPS sign %+.0f controller travel %.3f m\n", g_fps, sign, travel);
        }
        panel(0, .75f, 0);
        start(false, 1.1f, sign * .72f);
        DoorBlock retry{};
        retry.actor = &a;
        retry.counterSpeed = 1.8f;
        memcpy(retry.accepted, testDoor.world, sizeof retry.accepted);
        memcpy(retry.attempted, testDoor.world, sizeof retry.attempted);
        testDoor.playerPush = (int)sign;
        testDoor.blocked = &retry;
        reaction_frame(1, dt);
        check(!ragdoll_reacting(&a), "no counter while the opener is still approaching");
        a.top[11] = sign * .39f;
        reaction_frame(1, dt);
        check(ragdoll_reacting(&a), "a fresh contact reaches the approaching opener");
        testDoor.blocked = nullptr;
        testDoor.playerPush = 0;
    }

    // At the warehouse the native capsule can reverse a closing leaf
    // about 30 degrees from the jamb, before it meets the chest.
    auto warehouse = [&](float angle) {
        const float hingeX = 11.84375f, hingeZ = 65.75f;
        panel(-1.57079633f - angle, hingeX - .75f * sinf(angle), hingeZ + .75f * cosf(angle));
        testDoor.world[10] = kFloor + 1.25f;
        testDoor.half[0] = .75f;
        testDoor.half[1] = 1.25f;
        testDoor.half[2] = .03125f;
    };
    float oldEdge = g_edge_z;
    g_edge_z = 80.f; // Include the warehouse threshold at Z = 66.5 m.
    testEnemyRadius = .4f;
    for (bool reverse : {false, true}) {
        warehouse(reverse ? .50f : .78f);
        start(false, 12.f, 66.36f);
        bool pushed = false;
        for (int j = 1; j <= frames(.55f); ++j) {
            float delta = fminf(.28f, 1.43f * dt * j);
            warehouse(reverse ? .50f + delta : .78f - delta);
            ragdoll_observe(&a);
            reaction_frame(1, dt);
            pushed |= ragdoll_reacting(&a) != 0;
        }
        float shift = a.top[9] - 12.f;
        printf("warehouse partial door %.0f FPS receding %d travel %.3f m\n", g_fps, reverse, shift);
        check(!pushed && shift == 0, "an automatic return leaves the enemy under game control");
    }
    // The enemy can already be within one native radius of the closed
    // leaf after getting up. An aborted first step still has momentum.
    for (float yaw : {0.f, -1.57079633f}) {
        warehouse(0);
        testDoor.playerPush = -1;
        start(false, 12.f, 66.88f, yaw);
        DoorBlock first{};
        first.actor = &a;
        memcpy(first.accepted, testDoor.world, sizeof first.accepted);
        warehouse(-2.6f * dt);
        memcpy(first.attempted, testDoor.world, sizeof first.attempted);
        warehouse(0);
        testDoor.blocked = &first;
        reaction_frame(1, dt);
        testDoor.blocked = nullptr;
        for (int j = 0; j < frames(.45f); ++j)
            reaction_frame(1, dt);
        printf("warehouse aborted door %.0f FPS yaw %.2f travel %.3f m\n", g_fps, yaw, a.top[9] - 12.f);
        check(a.top[9] > 12.10f && a.top[9] < 13.2f, "a blocked first step pushes the nearby enemy away");
    }
    testEnemyRadius = .31f;
    testDoor.playerPush = 0;
    g_edge_z = oldEdge;

    panel(0, 0, -.33f);
    start(false, 0, 0);
    ragdoll_release_down();
    panel(0, 0, .03f);
    ragdoll_observe(&a);
    reaction_frame(1, dt);
    check(!ragdoll_reacting(&a), "a new door pose after a load has no inherited sweep");
    panel(0, 0, .15f);
    ragdoll_observe(&a);
    reaction_frame(1, dt);
    check(!ragdoll_reacting(&a), "a door moving away does not shove a bystander");

    for (int open : {0, 1}) {
        panel(0, 0, -.62f);
        start(true, 0, 0);
        if (open) {
            for (int j = 0; j < frames(.45f); ++j) {
                panel(0, 1.75f * (j + 1) / frames(.45f), -.62f);
                reaction_frame(1, dt);
            }
        }
        float velocity[] = {0, .35f, -15.0f};
        ragdoll_moving(&a, velocity);
        float deepest = 0;
        for (int j = 0; j < frames(.55f); ++j) {
            reaction_frame(1, dt);
            check(ragdoll_state(&a, &body), "door retains the corpse");
            deepest = fminf(deepest, body.pelvis[2]);
        }
        printf("door open %d furthest pelvis %.3f m (leaf at -0.62)\n", open, deepest);
        check(open ? deepest < -1 : deepest > -.62f, "a closed door blocks a fast body and an open one clears the passage");
    }
    panel(0, 0, -1.6f);
    start(true, 0, 0);
    for (int j = 0; j < frames(4.0f); ++j)
        reaction_frame(1, dt);
    check(ragdoll_state(&a, &body) && !body.awake, "resting body beside a closed door sleeps");
    float before = body.pelvis[2];
    for (int j = 0; j < frames(.85f); ++j) {
        panel(0, 0, -1.6f + 2.45f * (j + 1) / frames(.85f));
        reaction_frame(1, dt);
    }
    check(ragdoll_state(&a, &body) && body.awake && body.pelvis[2] > before + .35f,
          "an opening leaf wakes and pushes a sleeping corpse");
    printf("door moved sleeping body %.3f m\n", body.pelvis[2] - before);
    testDoor = {};

    // Part 2 Chapter 4. Both room meshes meet at X=26.375. Drop a body
    // straight onto the seam, then shut the office door across it.
    g_profile_triangles = [](void*, float* out, int capacity) {
        if (capacity < 32)
            return 0;
        auto strip = [&](float x0, float x1, float z0, float z1) {
            const float y = kFloor;
            const float floor[] = {x0,y,z0, x0,y,z1, x1,y,z1, x0,y,z0, x1,y,z1, x1,y,z0};
            memcpy(out, floor, sizeof floor);
            out += 18;
        };
        strip(18, 26.1875f, -18, 0);
        strip(26.1875f, 26.3125f, -13.f, -11.25f);
        strip(26.3125f, 26.375f, -12.875f, -11.375f);
        strip(26.375f, 26.4375f, -12.875f, -11.375f);
        strip(26.4375f, 27.6875f, -13.f, -11.25f);
        strip(27.6875f, 34, -18, 0);
        // The narrow strips end at the jambs. Without their vertical
        // faces a closing door could shove a shoulder off the test mesh.
        auto wall = [&](float x0, float z0, float x1, float z1) {
            const float y = kFloor, h = y + 3;
            const float side[] = {x0,y,z0, x1,y,z1, x1,h,z1, x0,y,z0, x1,h,z1, x0,h,z0};
            memcpy(out, side, sizeof side);
            out += 18;
        };
        wall(26.1875f,-13, 26.3125f,-13);
        wall(26.3125f,-13, 26.3125f,-12.875f);
        wall(26.3125f,-12.875f, 26.4375f,-12.875f);
        wall(26.4375f,-12.875f, 26.4375f,-13);
        wall(26.4375f,-13, 27.6875f,-13);
        wall(27.6875f,-11.25f, 26.4375f,-11.25f);
        wall(26.4375f,-11.25f, 26.4375f,-11.375f);
        wall(26.4375f,-11.375f, 26.3125f,-11.375f);
        wall(26.3125f,-11.375f, 26.3125f,-11.25f);
        wall(26.3125f,-11.25f, 26.1875f,-11.25f);
        return 32;
    };
    for (float sign : {-1.f, 1.f}) {
        auto office = [&](float opening) {
            float angle = opening * sign * 1.57079633f;
            panel(angle - 1.57079633f, 26.375187f + .71875f * sinf(angle), -12.84375f + .71875f * cosf(angle));
            testDoor.world[10] = kFloor + 1.5f;
            testDoor.half[0] = .75f;
            testDoor.half[1] = 1.5f;
            testDoor.half[2] = .035f; // Minimum collision half-thickness in door_game.inl.
        };
        office(1);
        start(true, 26.375f - sign * .07f, -12.125f, -sign * 1.57079633f);
        const float v[] = {sign * 1.15f, -.8f, 0};
        ragdoll_moving(&a, v);
        float low = 1, fall = 1, seam = 1;
        int asleep = 0;
        for (int j = 0; j < frames(30.f); ++j) {
            office(fmaxf(0, fminf(1, (4.1f - j * dt) / 1.1f)));
            reaction_frame(1, dt);
            check(ragdoll_state(&a, &body), "body on the office threshold stays physical");
            low = fminf(low, body.bounds_min[1] - kFloor);
            if (j < frames(3.f))
                fall = low;
            if (j == frames(2.f))
                seam = body.bounds_min[1] - kFloor;
            // Pinned limbs may still be sliding at 16 s. Keep checking
            // every frame until sleep and the six-step rest correction.
            asleep = body.awake ? 0 : asleep + 1;
            if (j + 1 >= frames(16.f) && asleep >= frames(.15f))
                break;
        }
        float rest = body.bounds_min[1] - kFloor;
        printf("office threshold %.0f FPS sign %+.0f impact %.4f fallen %.4f closing %.4f rest %.4f\n",
               g_fps, sign, fall, seam, low, rest);
        check(fall > -.02f && fabsf(seam) < .005f, "neither side loses the floor on impact");
        check(low > -.035f && fabsf(rest) < .005f && !body.awake, "door releases the body onto the floor");
    }
    // At the office the leaf hit Max near (26.80, -12.27), roughly
    // 35 degrees open. At this angle it cannot yet reach an opener
    // just outside the room. Keep him offscreen throughout the return.
    void* previousBoss = g_boss;
    g_boss = &a;
    check(game_boss(&a) && !config_boss_falls(), "office boss protected against bullet knockdowns");
    for (float sign : {-1.f, 1.f}) {
        ragdoll_drop_all();
        const float initial = 26.375f - sign * .375f;
        upright(a, initial, -12.125f);
        hiddenBehindDoor = a.top;
        DoorBlock counter{};
        counter.actor = &a;
        counter.counterSpeed = 1.8f;
        bool hit = false;
        float travel = 0;
        for (int j = 0; j < frames(.8f); ++j) {
            float t = j * dt;
            float angle = sign * .61f * fmaxf(0, 1.f - t / .40f);
            panel(angle - 1.57079633f, 26.375f + .75f * sinf(angle), -12.875f + .75f * cosf(angle));
            testDoor.world[10] = kFloor + 1.5f;
            testDoor.half[0] = .75f;
            testDoor.half[1] = 1.5f;
            memcpy(counter.accepted, testDoor.world, sizeof counter.accepted);
            memcpy(counter.attempted, testDoor.world, sizeof counter.attempted);
            testDoor.playerPush = t < .55f ? (int)sign : 0;
            testDoor.blocked = t < .55f ? &counter : nullptr;
            ragdoll_advance(dt);
            hit |= ragdoll_reacting(&a) != 0;
            if (!j)
                check(!hit, "the opening panel has not reached the far side");
            travel = fmaxf(travel, sign * (initial - a.top[9]));
        }
        hiddenBehindDoor = nullptr;
        printf("office return %.0f FPS sign %+.0f hit %d hidden controller travel %.3f m\n",
               g_fps, sign, hit, travel);
        check(hit && travel > .2f && travel < 1.5f, "a returning door pushes the hidden opener out of the doorway");
    }
    // Jammed office door, level 2-4. At the rejected step the opener
    // stood at (26.28, -12.08), about .40 m from the angled panel.
    // Check where the actor stands after recovery, not just peak travel.
    for (float sign : {-1.f, 1.f}) {
        float angle = sign * .43f;
        panel(angle - 1.57079633f, 26.375f + .71875f * sinf(angle), -12.84375f + .71875f * cosf(angle));
        testDoor.world[10] = kFloor + 1.5f;
        testDoor.half[0] = .75f;
        testDoor.half[1] = 1.5f;
        testDoor.half[2] = .035f;
        float initial = 26.375f - sign * .095f;
        start(false, initial, -12.08f, sign * 1.57079633f);
        DoorBlock jam{};
        jam.actor = &a;
        jam.counterSpeed = 2.4f;
        memcpy(jam.accepted, testDoor.world, sizeof jam.accepted);
        memcpy(jam.attempted, testDoor.world, sizeof jam.attempted);
        testDoor.playerPush = (int)sign;
        testDoor.blocked = &jam;
        float onset = -1, atFall = 0;
        // The fallback rise from the back takes .75 + 1.55 + .64 s.
        for (int j = 0; j < frames(3.4f); ++j) {
            reaction_frame(1, dt);
            testDoor.playerPush = 0;
            testDoor.blocked = nullptr;
            if (onset < 0 && ragdoll_downed(&a)) {
                onset = (j + 1) * dt;
                atFall = sign * (initial - a.top[9]);
            }
        }
        float distance = sign * (initial - a.top[9]);
        printf("office jam %.0f FPS sign %+.0f fall %.3f x at fall %.3f recovered %.3f m sideways %.3f m\n",
               g_fps, sign, onset, atFall, distance, a.top[11] + 12.08f);
        check(onset > 0 && onset <= .25f && !ragdoll_reacting(&a) && !ragdoll_downed(&a),
              "a forceful counter topples the boss once and lets him get up");
        check(distance > .70f && distance < 2.3f && distance > atFall + .15f,
              "the controller follows the falling boss away from the threshold through recovery");
    }
    // On the later attempts the controllers stop .88 m apart, with
    // the opener much closer to the closed leaf. Keep the same door,
    // actor and world while he gets up and returns to the threshold.
    panel(-1.57079633f, 26.375f, -12.125f);
    testDoor.half[0] = .75f;
    testDoor.half[1] = 1.5f;
    testDoor.half[2] = .035f;
    testDoor.world[10] = kFloor + 1.5f;
    for (int attempt = 1; attempt <= 3; ++attempt) {
        upright(a, 26.60f, -11.89f);
        placement_at(-1.57079633f, 26.60f, kFloor, -11.89f, a.top);
        ragdoll_observe(&a);
        reaction_frame(1, dt);
        check(!ragdoll_downed(&a) && !ragdoll_reacting(&a), "no push when the opener returns by himself");
        DoorBlock jam{};
        jam.actor = &a;
        jam.counterSpeed = 2.4f;
        memcpy(jam.accepted, testDoor.world, sizeof jam.accepted);
        memcpy(jam.attempted, testDoor.world, sizeof jam.attempted);
        testDoor.playerPush = -1;
        testDoor.blocked = &jam;
        bool fell = false;
        for (int j = 0; j < frames(3.4f); ++j) {
            reaction_frame(1, dt);
            // As in game_doors, consume the pending contact at takeover
            // or expire it if the physical panel never clears the actor.
            if (ragdoll_reacting(&a) || ragdoll_downed(&a) || (j + 1) * dt >= .55f) {
                testDoor.playerPush = 0;
                testDoor.blocked = nullptr;
            }
            fell |= ragdoll_downed(&a) != 0;
        }
        printf("office repeat %.0f FPS attempt %d outward %.3f m\n", g_fps, attempt, a.top[9] - 26.60f);
        check(fell && !ragdoll_downed(&a) && !ragdoll_reacting(&a) && a.top[9] > 27.3f,
              "each fresh push clears the same opener from the doorway");
    }
    g_boss = previousBoss;
    testDoor = {};
    g_profile_triangles = nullptr;

    const float back[] = {0, 0, -1};
    for (bool wall : {false, true}) {
        g_wall_z = wall ? -.42f : 0;
        start(false, 0, 0);
        check(ragdoll_react(&a, kTorso, nullptr, back, 36, 8, 3), "reach toward a nearby wall");
        bool reaching = false, touch = false;
        for (int j = 0; j < frames(.65f); ++j) {
            reaction_frame(1, dt);
            if (!ragdoll_state(&a, &body))
                break;
            reaching |= body.support_hand >= 0;
            touch |= body.support_touch != 0;
            if (body.support_hand >= 0 && ragdoll_reaction_state(&a, &reaction)) {
                check(reaction.hand != body.support_hand || reaction.reach == 0, "wound and support use different arms");
                check(!(reaction.firing & (body.support_hand == kHandR ? 1 : 2)), "bracing hand cannot fire");
            }
        }
        printf("wall %d reach %d real contact %d\n", wall, reaching, touch);
        check(wall ? reaching && touch : !reaching && !touch, "only an actual reachable wall can brace the arm");
    }
    for (float wall : {-.42f, -2.0f}) {
        g_wall_z = wall;
        start(false, 0, 0);
        check(ragdoll_react(&a, kTorso, nullptr, back, 21.25f, 9, 3), "fatal torso hit beside wall");
        a.alive_dead = true;
        check(ragdoll_spawn(&a, 0), "death before the first balance step");
        bool reached = false, touch = false;
        for (int j = 0; j < frames(1.0f); ++j) {
            reaction_frame(1, dt);
            check(ragdoll_state(&a, &body) && !body.protecting, "fatal reach never resumes living protection");
            reached |= body.support_hand >= 0;
            touch |= body.support_touch != 0;
        }
        printf("fatal wall %.2f reach %d contact %d released %d\n", wall, reached, touch, body.support_hand < 0);
        check(wall > -.5f ? reached && touch : !reached && !touch, "only a nearby wall can sustain a dying arm");
        check(body.support_hand < 0 && !ragdoll_reaction_count(), "a dead hand slips from the wall");
    }
    g_wall_z = 0;
    auto oldMesh = g_profile_triangles;
    g_profile_triangles = [](void*, float* out, int capacity) {
        float y = kFloor, h = y + 1.02f, e = .30f, r = 30;
        const float mesh[] = {
            -r,y,-r, -r,y,r,  r,y,r,  -r,y,-r, r,y,r, r,y,-r,
            -1,h,e,  -1,h,1,  1,h,1,  -1,h,e,  1,h,1, 1,h,e,
            -1,h-.07f,e, 1,h,e, 1,h-.07f,e, -1,h-.07f,e, -1,h,e, 1,h,e
        };
        if (capacity < 6)
            return 0;
        memcpy(out, mesh, sizeof mesh);
        return 6;
    };
    start(false, 0, 0);
    const float forward[] = {0, 0, 1};
    check(ragdoll_react(&a, kTorso, nullptr, forward, 32, 8, 3), "reach toward a counter");
    bool palm = false;
    for (int j = 0; j < frames(.72f); ++j) {
        reaction_frame(1, dt);
        if (ragdoll_state(&a, &body)) {
            float wrist[3];
            game_bone_point(&a, "Hand-R", wrist);
            palm |= body.support_touch && body.support_hand == kHandR && wrist[1] > kFloor + .98f && wrist[2] > .21f;
        }
    }
    check(palm, "the forward arm loads the top of the counter");
    g_profile_triangles = oldMesh;
    for (bool lethal : {false, true}) {
        start(false, 0, 0);
        check(ragdoll_react(&a, kTorso, nullptr, back, 87.5f, 9, 3), "loss of balance");
        bool protectedFall = false, released = false;
        for (int j = 0; j < frames(1.85f); ++j) {
            reaction_frame(1, dt);
            if (!ragdoll_state(&a, &body))
                break;
            if (body.protecting && !protectedFall) {
                if (lethal) {
                    a.alive_dead = true;
                    check(ragdoll_spawn(&a, 0), "death interrupts a braced fall");
                }
                protectedFall = true;
            } else if (protectedFall && !body.protecting)
                released = true;
            if (body.protecting)
                check(body.max_gap < .055f && isfinite(body.max_speed), "bounded joints during active landing");
        }
        check(protectedFall && released && (lethal ? ragdoll_has(&a) : ragdoll_downed(&a)),
              "landing arms release on death or before recovery");
    }
    ragdoll_drop_all();
    // At 0.965 m the dive reached Vince's door, but the original direct
    // impact was blocked by the panel. Transfer its speed just once.
    void* oldPlayer = g_test_player;
    Actor& player = g_actor[0];
    g_test_player = &player;
    g_boss = &a;
    upright(player, 0, -.715f);
    upright(a, 0, .25f);
    knock_reset();
    float incoming[] = {0, kFloor + .975f, -.715f - 5.04f * dt};
    float target[] = {0, kFloor + .975f, .25f};
    knock_frame(&player, incoming, dt);
    knock_animation(&player, 28);
    knock_candidate(&a, target, .31f);
    incoming[2] = -.715f;
    knock_frame(&player, incoming, dt);
    float velocity[3];
    check(!knock_door_velocity(&player, &g_actor[2], velocity) &&
          knock_door_velocity(&player, &a, velocity) && velocity[2] > 5.f,
          "only the contacted opener receives the dive velocity");
    panel(0, 0, 0);
    DoorBlock impact{};
    impact.actor = &a;
    impact.counterSpeed = fminf(2.4f, velocity[2]);
    memcpy(impact.accepted, testDoor.world, sizeof impact.accepted);
    memcpy(impact.attempted, testDoor.world, sizeof impact.attempted);
    testDoor.playerPush = 1;
    testDoor.blocked = &impact;
    ragdoll_advance(dt);
    check(ragdoll_reacting(&a) && !knock_door_velocity(&player, &a, velocity),
          "the door transfers a dive to the boss without a second direct impact");
    testDoor = {};
    knock_reset();
    ragdoll_drop_all();
    g_test_player = oldPlayer;
    g_boss = previousBoss;
    g_level_on = level;
    g_quiet = quiet;
    g_weapon = weapon;
    write_ini(path, "");
    config_load(path);
}
