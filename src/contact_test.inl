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
    auto start = [&](bool dead, float x, float z) {
        ragdoll_drop_all();
        upright(a, x, z);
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
