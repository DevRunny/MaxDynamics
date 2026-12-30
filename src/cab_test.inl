// The two drivers are attached to opposite-facing trucks. Supply the original
// controller pose each frame, independently of any temporary render root.
static void check_cabs(const wchar_t* path, bool full) {
    const bool level = g_level_on, quiet = g_quiet;
    const int weapon = g_weapon;
    const float dt = 1.0f / g_fps;
    g_level_on = g_quiet = true;
    g_weapon = 3;
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n[Knockdown]\r\nEnabled=1\r\nGrenadeBlastEnemies=1\r\n");
    config_load(path);
    Actor& a = g_actor[1];
    int keys[CAB_COUNT + 1]{};
    auto start = [&](int driver) {
        ragdoll_drop_all();
        g_cab = {};
        g_cab.driver = &a;
        g_cab.sample.key = &keys[driver];
        cab_shape(driver, &g_cab.sample);
        upright(a);
        if (driver == 2) {
            // The shotgunner crouches in the window. Match the bent knees
            // and roughly 56 cm pelvis height seen in the failing scene.
            Stance pose = kStances[3];
            pose.height = .51f;
            pose.lean = 20;
            pose.hip[0] = 72;
            pose.hip[1] = 92;
            pose.knee[0] = 120;
            pose.knee[1] = 99;
            float pos[64][3], world[64][12];
            stance_positions(pose, pos);
            skeleton_world(pos, world);
            set_pose(a, world);
            a.alive_dead = false;
        }
        placement_at(driver == 1 ? 1.57079633f : -1.57079633f, 17.30f, kFloor + 7.075f, 8, a.top);
        memcpy(g_cab.sample.world, a.top, sizeof a.top);
    };

    // Sample the varying speeds of the 20 m approach, the 37 m return
    // and the second truck's 13 m run. Distances are relative to the cab
    // when the hit arrives, so the fall straddles the fastest part.
    auto travel = [](int track, float t) {
        static const float metres[][11] = {
            {0, .12f, .54f, 1.79f, 4.56f, 8.63f, 13.03f, 16.82f, 19.00f, 19.84f, 20},
            {0, .20f, 1.12f, 2.61f, 4.44f, 6.42f, 8.42f, 10.26f, 11.80f, 12.79f, 13},
            {0, .28f, .92f, 2.51f, 5.59f, 10.32f, 15.49f, 20.82f, 26.22f, 31.63f, 37}
        };
        float u = fminf(10, 3 + t * 10 / (track == 0 ? 5 : track == 1 ? 10 : 7));
        int i = (std::min)(int(u), 9);
        const float* s = metres[track];
        return (track == 2 ? 1 : -1) * (s[i] + (s[i+1] - s[i]) * (u-i) - s[3]);
    };
    auto no_controller_moves = []() {
        check(g_cab.scans == 0, "the yard floor is never scanned as the driver's landing");
        check(!g_cab.follows && !g_cab.shifts, "the truck script alone moves its character");
    };

    enum Scene { Wounded, Blast, Fatal, Impact };
    for (Scene scene : {Wounded, Blast, Fatal, Impact}) {
        if (!full && scene != Wounded)
            break;
        for (int driver : {2, 1}) {
            if (!full && driver != 2)
                continue;
            start(driver);
            float* cab = g_cab.sample.world;
            float initial[kNodes][12];
            for (int i = 0; i < kNodes; ++i)
                memcpy(initial[i], a.node[i].local, sizeof initial[i]);
            const int track = driver == 1 && scene == Impact ? 2 : driver - 1;
            const float rear[] = {-cab[6], 0, -cab[8]};
            const float right[] = {cab[0], 0, cab[2]};
            if (scene == Impact) {
                a.alive_dead = true;
                check(ragdoll_spawn(&a, .35f), "direct death on a moving truck");
                float velocity[] = {12 * right[0], .2f, 12 * right[2]};
                ragdoll_moving(&a, velocity);
            } else if (scene == Blast) {
                const float center[] = {cab[9] - right[0] * .33f, cab[10] + .55f, cab[11] - right[2] * .33f};
                check(ragdoll_blast_knock(&a, center, 2.5f), "blast throws a driver at the side wall");
            } else {
                check(ragdoll_react(&a, kTorso, nullptr, rear, 21.25f, 9, 3), "driver reacts to the first hit");
            }
            float low = 2, high = 0, rearZ = 5, sideX = -2, floorGap = 2;
            int liveFrames = 0;
            bool inside = true;
            const bool fatal = scene == Fatal || scene == Impact;
            const int count = frames(fatal ? 7.25f : 5);
            for (int frame = 1; frame <= count; ++frame) {
                if (frame == frames(.16f) && (scene == Wounded || scene == Fatal)) {
                    check(ragdoll_react(&a, kLoLegR, nullptr, rear, 87.5f, 9, 15), "a second wound reaches the driver");
                    if (scene == Fatal) {
                        a.alive_dead = true;
                        check(ragdoll_spawn(&a, 0), "death takes over the driver's live reaction");
                    }
                }
                cab[9] = 17.30f + travel(track, frame * dt);
                memcpy(a.top, cab, sizeof a.top);
                ragdoll_advance(dt);
                draw(1, cab);
                float hips[12];
                world_of(a, node_index("Pelvis"), hips);
                memcpy(a.top, cab, sizeof a.top);
                RagdollState body{};
                if (!ragdoll_state(&a, &body) || !body.built)
                    break;
                ++liveFrames;
                // A limb can hang over the open side. Check every part
                // against the metal actually beneath it, including the step.
                for (int part = 0; part < RAGDOLL_PARTS; ++part) {
                    const float* p = body.cab_local[part];
                    float x = p[0] + kCabFeet[driver - 1][0], z = p[2] + kCabFeet[driver - 1][2];
                    bool deck = x >= -.75f && x <= .4375f && z >= 2.625f && z <= 3.625f;
                    bool step = x >= -1.75f && x < -.75f && z >= 2.625f && z <= 3.5625f;
                    if (deck || step)
                        floorGap = fminf(floorGap, p[1] + (step ? .03125f : 0));
                    if (p[1] < -.06f)
                        inside &= part >= kUpArmR && part <= kHandL && x < -.75f && !step;
                }
                // Check both the simulated pelvis and the pose shown during
                // recovery, including interpolated draws above solver rate.
                for (const float* p : {body.pelvis, hips + 9}) {
                    float x = (p[2] - cab[11]) * cab[2] + kCabFeet[driver - 1][0];
                    float z = (p[0] - cab[9]) * cab[6] + kCabFeet[driver - 1][2];
                    float y = p[1] - cab[10];
                    low = fminf(low, y);
                    high = fmaxf(high, y);
                    rearZ = fminf(rearZ, z);
                    sideX = fmaxf(sideX, x);
                    inside &= y > -.03f && y < 2.13f && x > -1.75f && x < .5f && z > 2.20f && z < 4.06f;
                }
            }
            printf("cab %d scene %d frames %d pelvis y %.3f..%.3f rear %.3f right %.3f lowest %.3f reads %d\n",
                driver, scene, liveFrames, low, high, rearZ, sideX, floorGap, g_cab.reads);
            check(inside && floorGap > -.015f, "the moving floor and solid walls hold the driver");
            if (scene == Impact)
                check(sideX > .10f && sideX < .40f, "a fast body reaches the right panel and stops inside it");
            check(liveFrames >= frames(.35f) && high - low > .04f, "the driver still moves under physics");
            check(g_cab.reads >= liveFrames && g_cab.reads <= liveFrames + 4, "one cab sample per frame, independent of solver steps");
            no_controller_moves();
            if (fatal) {
                check(liveFrames == count && ragdoll_has(&a), "the dead driver stays aboard through acceleration and braking");
            } else {
                check(!ragdoll_reacting(&a) && !ragdoll_downed(&a) && !ragdoll_has(&a), "driver resumes the original combat state");
                for (int i = 0; i < kNodes; ++i)
                    check(same(initial[i], a.node[i].local, 12), "restore the original driver pose");
            }
        }
    }

    // Part2_Level2b. After singledodgeright the operator is 3.44 m
    // across the deck from the spawn point, beside the cabinet.
    for (bool fatal : {false, true}) {
        start(CAB_RIDE);
        float* cab = g_cab.sample.world;
        placement_at(0, 2.5f + 1.84375f, .875f, (fatal ? 28.06f : 37.64f) + .46875f, cab);
        float home[12];
        auto operator_pose = [&]() {
            placement_at(3.14159265f, cab[9] - 3.44375f, .89f, cab[11] - .46875f, home);
            memcpy(a.top, home, sizeof home);
        };
        operator_pose();
        const float shot[] = {0, 0, -.99f};
        check(ragdoll_react(&a, fatal ? kTorso : kLoLegR, nullptr, shot, 10, 5, 1),
            "a hit beside the crane cabinet starts a physical reaction");
        if (fatal) {
            a.alive_dead = true;
            check(ragdoll_spawn(&a, 0), "the dying operator keeps the moving deck");
        } else {
            check(ragdoll_knock(&a, shot, 4, 1), "knock down the operator on the moving crane");
        }
        bool aboard = true;
        float low = 2;
        int live = 0;
        for (int i = 1; i <= frames(5); ++i) {
            float t = i * dt;
            cab[11] = (fatal ? 28.06f : 37.64f) + .46875f - 3.1f * fminf(2, t);
            cab[9] = 2.5f + 1.84375f + fmaxf(0, t - 2) * 1.5f;
            operator_pose();
            ragdoll_advance(dt);
            draw(1, home);
            float hips[12];
            world_of(a, node_index("Pelvis"), hips);
            RagdollState s{};
            if (!ragdoll_state(&a, &s))
                break;
            ++live;
            for (const float* p : {s.pelvis, hips + 9}) {
                low = fminf(low, p[1] - cab[10]);
                aboard &= fabsf(p[0] - cab[9] + 1.84375f) < 2.55f && fabsf(p[2] - cab[11] + .46875f) < 2.50f;
            }
        }
        printf("crane deck fatal %d frames %d minimum hip clearance %.3f\n", fatal, live, low);
        check(aboard && low > .03f && low < .8f, "the crane carries the fallen operator above its deck");
        check(fatal ? live == frames(5) : live >= frames(.35f) && !ragdoll_has(&a),
            "the survivor recovers and the corpse stays aboard");
        no_controller_moves();
    }

    // Both simple platforms and a cabin with an opening move independently
    // of the render list. Release the body onto the real floor on command.
    enum LiftCase { BoxLift, MeshLift, OffscreenLift, LateLevel };
    for (LiftCase lift : {BoxLift, MeshLift, OffscreenLift, LateLevel}) {
        const bool mesh = lift == MeshLift;
        const bool offscreen = lift == OffscreenLift || lift == LateLevel;
        ragdoll_drop_all();
        g_level_on = lift != LateLevel;
        g_cab = {};
        static PlatformMesh car;
        const float deck[][9] = {
            {-2,0,-2, -2,0,2, 1,0,2}, {-2,0,-2, 1,0,2, 1,0,-2}
        };
        memcpy(car.triangle, deck, sizeof deck);
        car.count = mesh ? 2 : 0;
        testDoor = {};
        testDoor.key = &car;
        testDoor.platform = &car;
        testDoor.half[0] = testDoor.half[2] = 2;
        testDoor.half[1] = .015625f;
        const float y = kFloor + 7;
        placement_at(0, 0, y - (mesh ? 0 : testDoor.half[1]), 0, testDoor.world);
        upright(a);
        a.top[10] = y;
        float home[12];
        memcpy(home, a.top, sizeof home);
        a.alive_dead = true;
        check(ragdoll_spawn(&a, 0), "death on a lift");
        RagdollState s{};
        float low = 2, high = 0, landingLow = 3;
        for (int i = 0; i <= frames(lift == LateLevel ? 5.0f : 4.0f); ++i) {
            float t = i * dt;
            float height = y - fminf(4, 2 * t);
            testDoor.world[10] = height - (mesh ? 0 : testDoor.half[1]);
            if (t > 2.5f)
                testDoor.key = nullptr;
            ragdoll_advance(dt);
            if (!offscreen)
                draw(1, home);
            if (!ragdoll_state(&a, &s))
                break;
            landingLow = fminf(landingLow, s.pelvis[1] - kFloor);
            if (t < 2.45f) {
                low = fminf(low, s.pelvis[1] - height);
                if (t > 1)
                    high = fmaxf(high, s.pelvis[1] - height);
            }
        }
        if (lift == LateLevel) {
            // The room was missing when the lift stopped. Its temporary
            // support must hold the sleeper until the landing is visible.
            check(!s.awake && !ragdoll_riding(&a) && fabsf(s.pelvis[1] - (y - 4)) < .45f,
                "the unseen passenger sleeps on temporary support");
            g_level_on = true;
            draw(1, home);
            for (int i = 0; i < frames(2); ++i) {
                ragdoll_advance(dt);
                draw(1, home);
                if (!ragdoll_state(&a, &s))
                    break;
                landingLow = fminf(landingLow, s.pelvis[1] - kFloor);
            }
        }
        printf("lift mesh %d offscreen %d late %d min %.3f max %.3f landing %.3f\n",
            mesh, offscreen, lift == LateLevel, low, high, s.pelvis[1] - kFloor);
        check(low > .03f && high > 0 && high < .6f, "a descending lift supports the corpse until disabled");
        check(ragdoll_has(&a) && !ragdoll_riding(&a) && fabsf(s.pelvis[1] - kFloor) < .45f,
            "disabling the lift releases the corpse to the level");
        if (offscreen)
            check(landingLow > 0, "a passenger never passes through the lower floor");
        // Check the offscreen landing before a first draw can conceal a miss.
        if (lift == OffscreenLift)
            draw(1, home);
        testDoor = {};
    }
    // Two occupants in a moving car. A sleeping body should wake as the
    // lift rises. A fallen enemy must recover at the new landing height.
    {
        ragdoll_drop_all();
        static PlatformMesh lift;
        testDoor = {};
        testDoor.key = &lift;
        testDoor.platform = &lift;
        testDoor.half[0] = testDoor.half[2] = 2.25f;
        testDoor.half[1] = .11f;
        float home[12], other[12];
        placement_at(0, 0, kFloor + 1 - .11f, 0, testDoor.world);
        Actor& b = g_actor[2];
        upright(a, -.9f, 0);
        upright(b, .9f, 0);
        a.top[10] = b.top[10] = kFloor + 1;
        memcpy(home, a.top, sizeof home);
        memcpy(other, b.top, sizeof other);
        b.alive_dead = true;
        check(ragdoll_spawn(&b, 0), "corpse on the stationary lift");
        for (int i = 0; i < frames(2); ++i) {
            ragdoll_advance(dt);
            draw(2, other);
        }
        const float hit[] = {0, 0, 1};
        check(ragdoll_knock(&a, hit, 2, 1), "an enemy falls beside the corpse");
        bool carried = true;
        int live = 0;
        for (int i = 1; i <= frames(4); ++i) {
            float t = i * dt, y = kFloor + 1 + fminf(3, t * 1.5f);
            testDoor.world[10] = y - .11f;
            home[10] = other[10] = y;
            ragdoll_advance(dt);
            draw(1, home);
            draw(2, other);
            RagdollState s{};
            if (ragdoll_state(&a, &s)) {
                carried &= s.pelvis[1] > y - .04f;
                ++live;
            }
            carried &= ragdoll_state(&b, &s) && s.pelvis[1] > y - .04f && s.pelvis[1] < y + .65f;
        }
        check(carried && live >= frames(.35f) && !ragdoll_downed(&a) && ragdoll_riding(&b),
            "a single rising car carries both occupants throughout recovery");
        testDoor = {};
    }
    if (full) {
        start(CAB_RIDE);
        float* deck = g_cab.sample.world;
        placement_at(0, 0, kFloor + 7, 0, deck);
        memcpy(a.top, deck, sizeof a.top);
        a.top[9] -= 1.84375f;
        a.alive_dead = true;
        check(ragdoll_spawn(&a, 0), "open deck starts without a seat restraint");
        const float throwOverRail[] = {7, 8, 0};
        ragdoll_moving(&a, throwOverRail);
        for (int i = 0; i < frames(4); ++i) {
            ragdoll_advance(dt);
            draw(1, deck);
        }
        RagdollState thrown{};
        check(!ragdoll_riding(&a) && ragdoll_state(&a, &thrown) && fabsf(thrown.pelvis[1] - kFloor) < .45f,
            "a real throw over the railing lands on yard geometry");
        start(2);
        const float under[] = {a.top[9], a.top[10] - 3, a.top[11]};
        check(!ragdoll_blast_knock(&a, under, 2.5f) && !ragdoll_downed(&a),
            "the cab floor shields the driver from a blast directly below");
        no_controller_moves();
        for (bool missing : {false, true}) {
            start(2);
            const float back[] = {1, 0, 0};
            check(ragdoll_knock(&a, back, 7, 0), "start a fall before the truck disappears");
            reaction_frame(1, dt);
            g_cab.sample.key = missing ? nullptr : &keys[0];
            ragdoll_advance(dt);
            check(!ragdoll_downed(&a) && !ragdoll_has(&a), "a missing or replaced truck releases its driver");
            no_controller_moves();
            if (missing)
                check(!ragdoll_knock(&a, back, 7, 0), "an unavailable cab cannot start an unprotected fall");
        }
        start(1);
        a.alive_dead = true;
        check(ragdoll_spawn(&a, 0), "cab exists alongside an ordinary NPC");
        Actor& other = g_actor[2];
        upright(other, a.top[9], a.top[11]);
        other.alive_dead = true;
        check(ragdoll_spawn(&other, 0), "a pedestrian directly below gets normal physics");
        float home[12];
        memcpy(home, other.top, sizeof home);
        for (int i = 0; i < frames(2); ++i) {
            ragdoll_advance(dt);
            draw(1, g_cab.sample.world);
            draw(2, home);
        }
        RagdollState body{};
        check(ragdoll_state(&other, &body) && fabsf(body.pelvis[1] - kFloor) < .45f,
            "the pedestrian lands on the yard floor under the truck");
        no_controller_moves();
    }
    ragdoll_drop_all();
    g_cab = {};
    g_weapon = weapon;
    g_level_on = level;
    g_quiet = quiet;
}
