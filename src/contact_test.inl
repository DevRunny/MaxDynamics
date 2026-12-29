// Run these scenes without the game's renderer. A panel moves in the
// same level coordinates as the drawn actors and the cached world.
static void check_contacts(const wchar_t* path) {
    bool level = g_level_on, quiet = g_quiet;
    int weapon = g_weapon;
    g_level_on = g_quiet = true;
    g_weapon = 3;
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n");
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
    for (int outside : {0, 1}) {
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
        printf("swinging door at %.0f FPS, beyond jamb %d active %d max push %.3f m\n", g_fps, outside, active, shift);
        check(outside ? !active && !ragdoll_downed(&a) : active && shift > .12f,
              "only the enemy inside the sweep is pushed");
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
        check(reverse ? !pushed && shift == 0 : pushed && shift > .03f,
              "only the approaching door can push at native capsule distance");
    }
    // The enemy can already be within one native radius of the closed
    // leaf after getting up. An aborted first step still has momentum.
    for (float yaw : {0.f, -1.57079633f}) {
        warehouse(0);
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
    g_level_on = level;
    g_quiet = quiet;
    g_weapon = weapon;
    write_ini(path, "");
    config_load(path);
}
