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
    int keys[3]{};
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

    if (full) {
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
