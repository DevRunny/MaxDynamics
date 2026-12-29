// Stand on two feet rather than starting in the one-foot running pose
// recorded in the original sample. Keep the same bone coordinate frames.
static void upright(Actor& a, float x = 0, float z = 0) {
    float pos[64][3], world[64][12];
    for (int i = 0; i < kNodes; ++i)
        memcpy(pos[i], g_template[i].pos, 12);
    auto joint = [&](const char* name, float y, float offset) {
        float* v = pos[node_index(name)];
        v[0] = strstr(name,"-R") ? 0.125f : -0.125f;
        v[1] = y;
        v[2] = offset;
    };
    for (auto side : {"UpLeg-L", "UpLeg-R"}) joint(side, .86f, 0);
    for (auto side : {"LoLeg-L", "LoLeg-R"}) joint(side, .48f, .08f);
    for (auto side : {"Foot-L", "Foot-R"}) joint(side, .084f, -.05f);
    for (auto side : {"Toe-L", "Toe-R"}) joint(side, .03f, .09f);
    skeleton_world(pos, world);
    set_pose(a, world);
    a.alive_dead = false;
    a.target = true;
    placement_at(0, x, kFloor, z, a.top);
}

static void reaction_frame(int index, float dt) {
    ragdoll_advance(dt);
    float place[12];
    memcpy(place, g_actor[index].top, sizeof place);
    draw(index, place);
}

static void reaction_cost(int count, float dt) {
    ragdoll_drop_all();
    LARGE_INTEGER hz, a, b, c;
    QueryPerformanceFrequency(&hz);
    for (int i = 0; i < count; ++i) {
        Actor& actor = g_actor[i];
        upright(actor, 1.6f * (i % 6), 1.8f * (i / 6));
        const float incoming[] = {0, 0, -1};
        check(ragdoll_react(&actor, kTorso, nullptr, incoming, 21.25f, 9, 3), "parallel opponents");
    }
    check(ragdoll_reaction_count() == count, "independent controller slots");
    if (count == 24) {
        static Actor extra;
        upright(extra);
        extra.alive_dead = true;
        check(!ragdoll_spawn(&extra, 0) && ragdoll_reacting(&g_actor[0]),
            "full pool cannot evict a living opponent");
    }
    double sim = 0, pose = 0, worst = 0;
    int n = frames(1.0f);
    for (int j = 0; j < n; ++j) {
        QueryPerformanceCounter(&a);
        ragdoll_advance(dt);
        QueryPerformanceCounter(&b);
        for (int i = 0; i < count; ++i) {
            float place[12];
            memcpy(place, g_actor[i].top, sizeof place);
            draw(i, place);
        }
        QueryPerformanceCounter(&c);
        record_frame(count);
        double scale = 1000.0 / hz.QuadPart;
        sim += (b.QuadPart - a.QuadPart) * scale;
        pose += (c.QuadPart - b.QuadPart) * scale;
        worst = fmax(worst, (c.QuadPart - a.QuadPart) * scale);
    }
    printf("%d enemy reactions at %.0f FPS, mean physics %.3f ms pose %.3f ms, combined worst %.3f ms, %d still active\n",
        count, g_fps, sim / n, pose / n, worst, ragdoll_reaction_count());
}

static bool check_falling_aim(float dt) {
    Actor& a = g_actor[1];
    bool fired = false;
    for (int j = 0; j < frames(.65f); ++j) {
        float aim[3]{};
        int mask = ragdoll_reaction_aim(&a, aim);
        if (j * dt >= .35f)
            check(mask == -1, "a falling enemy loses the firing window within 350 ms");
        if (mask > 0) {
            float hips[12];
            world_of(a, node_index(kBoneName[kPelvis]), hips);
            check(mask == 1 && isfinite(aim[0]) && isfinite(aim[1]) && isfinite(aim[2]),
                "a falling pistol user can aim with the gun hand");
            check(hips[10] > kFloor + .20f, "a grounded enemy cannot keep firing");
            fired = true;
        }
        reaction_frame(1, dt);
    }
    check(ragdoll_downed(&a), "the firing window expires while the enemy is still down");
    return fired;
}

static void check_combat_balance(float dt) {
    Actor& a = g_actor[1];
    int fallingShots = 0;
    auto joint = [&](int part) {
        float m[12];
        world_of(a, node_index(kBoneName[part]), m);
        return V{m[9], m[10], m[11]};
    };
    // Two weapon stances, sidestepping, a forward sprint and a lateral
    // sprint. The original controller fell on every running test.
    for (int weapon : {3, 5, 7}) {
        bool heavy = weapon == 5, pellets = weapon == 7;
        int fell = 0, fired = 0, count = 0, legFalls = 0, crouchFalls = 0, sprintFalls = 0;
        float minFlex = 180, minUpright = 1, lateUp = 1;
        for (int pose = 0; pose < 7; ++pose) {
            for (int part : {kTorso, kPelvis, kUpLegR, kLoLegL, kFootR, kUpArmL}) {
                if (pellets && part < kUpLegR)
                    continue;
                for (float lateral : {0.0f, 0.9f, -0.75f}) {
                    ragdoll_drop_all();
                    auto animate = [&](float time) {
                        Stance sample = kStances[pose == 5 ? 3 : pose == 1 ? 1 : 0];
                        if (pose == 6) {
                            // Catch the runner in mid-stride. The pelvis is
                            // rising and the two legs swing independently.
                            sample.height = .86f + 1.5f * time;
                            sample.hip[0] = 32 + 140 * time;
                            sample.knee[0] = 60 - 180 * time;
                            sample.hip[1] = -9 - 120 * time;
                            sample.knee[1] = 10 + 140 * time;
                        }
                        float pos[64][3], world[64][12];
                        stance_positions(sample, pos);
                        skeleton_world(pos, world);
                        set_pose(a, world);
                        a.alive_dead = false;
                    };
                    if (pose < 2 || pose >= 5)
                        animate(-dt);
                    else if (pose == 2)
                        upright(a);
                    else
                        make_actor(a);
                    a.alive_dead = false;
                    a.target = true;
                    float place[12];
                    placement_at(0, 0, kFloor, 0, place);
                    memcpy(a.top, place, sizeof place);
                    ragdoll_observe(&a);
                    draw(1, place);
                    ragdoll_advance(dt);
                    if (pose == 2)
                        place[9] += dt * 1.15f;
                    if (pose == 3)
                        place[11] += dt * 3.8f;
                    if (pose == 4)
                        place[9] -= dt * 4.5f;
                    if (pose == 6) {
                        animate(0);
                        place[9] += dt * 6.8f;
                    }
                    draw(1, place);
                    V center = joint(part);
                    float hit[] = {center.x, center.y, center.z + .07f};
                    float incoming[] = {lateral, -.08f, -sqrtf(1 - lateral * lateral)};
                    // The pump shotgun delivered three pellets to one
                    // shin within the first tenth of a second in a live run.
                    for (int shot = 0; shot < (pellets ? 3 : 1); ++shot) {
                        if (shot)
                            reaction_frame(1, dt);
                        check(ragdoll_react(&a, part, hit, incoming, pellets ? 11.25f : heavy ? 51.25f : 21.25f,
                            heavy ? 10.f : 5.f, weapon), "combat stance hit");
                    }
                    float flex = 0;
                    int shots = 0;
                    for (int j = 0; j < frames(2.5f); ++j) {
                        reaction_frame(1, dt);
                        ReactionState r{};
                        if (!ragdoll_reaction_state(&a, &r))
                            break;
                        if (part >= kUpLegR && joint(kPelvis).y > kFloor + .72f)
                            lateUp = fminf(lateUp, unit(joint(kHead) - joint(kPelvis)).y);
                        if (part >= kUpLegR && r.elapsed < .32f) {
                            minUpright = fminf(minUpright, unit(joint(kHead) - joint(kPelvis)).y);
                            int root = part >= kUpLegL ? kUpLegL : kUpLegR;
                            V thigh = unit(joint(root + 1) - joint(root));
                            V shin = unit(joint(root + 2) - joint(root + 1));
                            flex = fmaxf(flex, acosf(fminf(1, dot(thigh, shin))) * 57.29578f);
                        }
                        shots += !!r.firing;
                    }
                    ++count;
                    fell += !!ragdoll_downed(&a);
                    crouchFalls += pose == 5 && ragdoll_downed(&a);
                    sprintFalls += pose == 6 && ragdoll_downed(&a);
                    fired += shots * dt >= .10f;
                    if (part >= kUpLegR) {
                        minFlex = fminf(minFlex, flex);
                        legFalls += !!ragdoll_downed(&a);
                        if (ragdoll_downed(&a))
                            fallingShots += check_falling_aim(dt);
                    }
                }
            }
        }
        printf("combat %s at %.0f FPS falls %d/%d leg falls %d/63 crouch %d/%d sprint %d/%d can fire %d min peak knee flex %.1f min up %.2f high pelvis up %.2f\n",
            pellets ? "Pump x3" : heavy ? "Desert Eagle" : "Beretta", g_fps, fell, count, legFalls,
            crouchFalls, count/7, sprintFalls, count/7, fired, minFlex, minUpright, lateUp);
        check(lateUp > .6f, "late leg reaction avoids folding over high hips");
        check(minFlex > 22 && minUpright > .65f, "wounded knee yields without folding the trunk");
        if (pellets) {
            check(legFalls <= 15, "three pellets in one leg can be absorbed in most stances");
            continue;
        }
        check(fell <= (heavy ? 36 : 18) && legFalls <= 9, "ordinary hits should not routinely floor a running opponent");
        check(crouchFalls <= 6 && sprintFalls <= 6, "crouching and running do not automatically trigger a fall");
        check(fired >= 78, "wounded enemies have a sustained firing opportunity");
    }
    printf("leg hits with a firing opportunity after loss of balance %d\n", fallingShots);
    check(fallingShots > 0, "an armed enemy who loses footing after a leg hit can still fire briefly");
}

static void check_boss_blasts(const wchar_t* path) {
    enum Scene { Disabled, Allowed, WrongSource, MasterOff, Paused, DirectHit, Fatal };
    void* previous = g_test_player;
    g_test_player = &g_actor[0];
    Actor& boss = g_actor[1];
    g_boss = &boss;
    const float start[] = {0, kFloor + 1, 3}, center[] = {0, kFloor + .06f, 0}, dir[] = {0, 0, -1};
    static int projectile;
    for (int weapon : {13, 14, 0}) {
        for (Scene scene : {Disabled, Allowed, WrongSource, MasterOff, Paused, DirectHit, Fatal}) {
            if ((scene == DirectHit || scene == Fatal) && weapon != 13)
                continue;
            ragdoll_drop_all();
            knock_reset();
            bool master = scene != MasterOff, matching = scene != WrongSource;
            bool enabled = scene == Allowed || scene == WrongSource || scene == MasterOff || scene == Paused;
            bool reacting = scene == Disabled || scene == Paused || scene == Fatal;
            bool grenades = (weapon != 0) == matching;
            char settings[320];
            sprintf_s(settings, "[Knockdown]\r\nMasterEnabled=%d\r\nEnabled=%d\r\nGrenadeImpact=%d\r\n"
                "GrenadeBlastEnemies=%d\r\nObjectBlastEnemies=%d\r\nGrenadeBlastPlayer=1\r\nObjectBlastPlayer=1\r\n"
                "[Bosses]\r\nBlastKnockdowns=%d\r\nBulletKnockdowns=1\r\n[EnemyReactions]\r\nEnabled=%d\r\n",
                master, scene == DirectHit, scene == DirectHit, grenades, !grenades, enabled, reacting);
            write_ini(path, settings);
            config_load(path);
            check(config_boss_blast() == (master && enabled), "boss blasts follow the knockdown master");
            upright(g_actor[0], 0, 2);
            upright(boss, 0, -2);
            upright(g_actor[2], 2, 0);
            knock_frame(game_player(), g_actor[0].top + 9, 1.f / g_fps);
            if (reacting)
                check(ragdoll_react(&boss, kTorso, nullptr, dir, 9, 5, 3), "boss reacting before blast");
            if (weapon) {
                g_weapon = weapon;
                policy_flight_begin(&projectile, start, 1, 0, dir);
                g_weapon = 3;
                if (scene == DirectHit)
                    policy_on_bullet(&boss, game_player(), 0, 80, 1, 0, "Torso");
            }
            for (float radius : {5.f, 10.f}) {
                if (!weapon && radius == 5.f)
                    continue;
                if (weapon)
                    check(policy_before_explosion(BLAST_EXPLOSION, &projectile) == weapon, "use the weapon at launch");
                for (int i = 0; i < 3; ++i)
                    if (!g_actor[i].alive_dead)
                        policy_on_bullet(&g_actor[i], weapon ? game_player() : &g_barrel, 0, 80, 8, 4, "");
                if (scene == Fatal && radius == 5.f) {
                    policy_on_death(&boss);
                    boss.alive_dead = true;
                }
                if (weapon)
                    policy_after_explosion(BLAST_EXPLOSION, weapon, center, radius);
            }
            if (weapon)
                policy_flight_end(start, center);
            if (scene == Paused) {
                // Re-enable before drawing to catch a stale queued fall.
                for (int on : {0, 1}) {
                    check(config_menu_set(MENU_BOSS_BLAST, (float)on), "change boss blasts before draw");
                    knock_apply_settings();
                }
            }
            for (int i = 0; i < 3; ++i)
                knock_draw(g_actor[i].top, g_actor[i].top);
            check(!!ragdoll_downed(game_player()) == master && !!ragdoll_downed(&g_actor[2]) == (master && matching),
                "the player and regular enemies still follow their own blast switches");
            check(!!ragdoll_downed(&boss) == (scene == Allowed || scene == DirectHit),
                "boss blasts require the matching source and leave direct grenade contact independent");
            if (scene == Disabled)
                check(!ragdoll_blast_knock(&boss, center, 1), "a disabled boss blast cannot bypass the queue");
            if (scene == Disabled || scene == Paused)
                check(ragdoll_reacting(&boss), "a suppressed blast leaves the boss's bullet reaction active");
            if (scene == Fatal) {
                RagdollState state{};
                check(ragdoll_state(&boss, &state) && state.built && state.max_speed > 3.f &&
                    !ragdoll_reacting(&boss), "a lethal blast still throws the boss's body");
            }
        }
    }
    ragdoll_drop_all();
    knock_reset();
    g_boss = nullptr;
    g_test_player = previous;
    printf("boss blast switches checked for grenade, M79 and scripted explosion at %.0f FPS\n", g_fps);
}

static void check_boss_reactions(float dt) {
    Actor& a = g_actor[1];
    g_boss = &a;
    const float dir[] = {0, 0, -1}, blast[] = {0, kFloor, 1};
    const int interval = frames(.08f);
    ragdoll_drop_all();
    upright(a);
    check(ragdoll_react(&a, kTorso, nullptr, dir, 87.5f, 9, 15) && ragdoll_reacting(&a),
        "a boss reacts to a strong rifle hit");
    for (int j = 0; j < frames(1.0f); ++j) {
        if (j && j % interval == 0 && j * dt < .60f)
            ragdoll_react(&a, kTorso, nullptr, dir, 15, 5, 8);
        reaction_frame(1, dt);
        check(!ragdoll_downed(&a), "automatic fire cannot knock a boss down");
        if ((j + 1) * dt >= .35f)
            check(!ragdoll_reacting(&a), "a burst cannot prolong or immediately restart a boss reaction");
    }

    auto recovery = [&](bool shoot) {
        ragdoll_drop_all();
        upright(a);
        check(ragdoll_react(&a, kLoLegL, nullptr, dir, 21.25f, 9, 3), "boss hit before a blast");
        reaction_frame(1, dt);
        check(ragdoll_reacting(&a) && ragdoll_blast_knock(&a, blast, 1) && ragdoll_downed(&a),
            "an explosion can knock down a reacting boss");
        int j = 0;
        for (; ragdoll_downed(&a) && j < frames(4.0f); ++j) {
            if (shoot && j * dt >= 1.8f && j % interval == 0)
                ragdoll_react(&a, kTorso, nullptr, dir, 28.75f, 10, 10);
            reaction_frame(1, dt);
        }
        check(j * dt > 1.9f && !ragdoll_downed(&a) && !ragdoll_has(&a) && !a.alive_dead,
            "the boss recovers from the blast");
        return j;
    };
    int normal = recovery(false), underFire = recovery(true);
    printf("boss recovery at %.0f FPS without shots %.3f s under fire %.3f s\n", g_fps, normal * dt, underFire * dt);
    // Both runs share the world's fractional 60 Hz step. At 144 FPS
    // they can start on different sides of the same physics tick.
    check(abs(normal - underFire) <= ceilf(g_fps / 60.0f), "shots cannot delay a boss getting back up");

    // Enable physical hits both during a flinch and in the cooldown after it.
    for (bool cooldown : {false, true}) {
        ragdoll_drop_all();
        upright(a);
        check(!config_boss_falls() && ragdoll_react(&a, kTorso, nullptr, dir, 9, 5, 3),
            "boss bullet falls start disabled");
        for (int j = 0; j < frames(cooldown ? .40f : .05f); ++j)
            reaction_frame(1, dt);
        check(ragdoll_reacting(&a) == !cooldown && config_menu_set(MENU_BOSS_FALLS, 1),
            "enable boss falls while paused");
        ReactionState state{};
        check(ragdoll_react(&a, kTorso, nullptr, dir, 87.5f, 9, 15) &&
            ragdoll_reaction_state(&a, &state) && state.wound == kTorso,
            "the next bullet gives a boss the ordinary wound response");
        for (int j = 0; ragdoll_reacting(&a) && j < frames(2.f); ++j)
            reaction_frame(1, dt);
        check(ragdoll_downed(&a) && ragdoll_react(&a, kTorso, nullptr, dir, 9, 5, 3),
            "a rifle can topple a boss and further hits reach the falling body");
        if (cooldown)
            check(ragdoll_blast_knock(&a, blast, 1) && !ragdoll_react(&a, kTorso, nullptr, dir, 28.75f, 10, 10),
                "a blast taking over the bullet fall restores protected recovery");
        check(config_menu_set(MENU_BOSS_FALLS, 0) && ragdoll_downed(&a) &&
            !ragdoll_react(&a, kTorso, nullptr, dir, 87.5f, 9, 15),
            "disabling boss falls protects recovery without cancelling the fall");
        for (int j = 0; ragdoll_downed(&a) && j < frames(5.f); ++j)
            reaction_frame(1, dt);
        check(!ragdoll_has(&a) && !a.alive_dead, "the boss finishes getting up after the option is disabled");
    }
    ragdoll_drop_all();
    g_boss = nullptr;
}

#include "step_test.inl"

static void check_fatal_motion(const wchar_t* path, float dt) {
    Actor& a = g_actor[1];
    const float back[] = {0, 0, -1};
    struct Finish {
        float duration = 0, drop = 0;
        int steps = 0;
    };
    auto finish = [&](int part, float speed, bool walking = false) {
        ragdoll_drop_all();
        upright(a);
        ReactionState pose{};
        if (walking) {
            check(ragdoll_react(&a, kTorso, nullptr, back, 21.25f, 6, 3), "take a step before the fatal hit");
            for (int j = 0; j < frames(.35f); ++j) {
                reaction_frame(1, dt);
                if (ragdoll_reaction_state(&a, &pose) && (pose.contacts == 1 || pose.contacts == 2))
                    break;
            }
            check(pose.contacts == 1 || pose.contacts == 2, "one supporting foot before death");
        }
        check(ragdoll_react(&a, part, nullptr, back, speed, 8, 3), "fatal round starts a reaction");
        RagdollState first{}, body{};
        ragdoll_state(&a, &first);
        a.alive_dead = true;
        check(ragdoll_spawn(&a, 0) && ragdoll_state(&a, &body) &&
            fabsf(first.max_speed - body.max_speed) < .001f, "a fatal round imparts its momentum once");
        int oldSteps = pose.steps;
        Finish result;
        for (int j = 0; j < frames(1.0f); ++j) {
            if (!ragdoll_reaction_state(&a, &pose))
                break;
            check(pose.dying && !pose.firing && !ragdoll_reacting(&a) && !ragdoll_downed(&a),
                "residual motion cannot fire or return to living recovery");
            result.steps = pose.steps - oldSteps;
            result.duration = (j + 1) * dt;
            reaction_frame(1, dt);
            check(ragdoll_state(&a, &body) && isfinite(body.max_speed) && body.max_gap < .055f,
                "bounded joints during the last step");
            result.drop = fmaxf(result.drop, first.pelvis[1] - body.pelvis[1]);
        }
        printf("fatal %d speed %.2f walking %d steps %d drive %.3f s drop %.3f m\n",
            part, speed, walking, result.steps, result.duration, result.drop);
        check(!ragdoll_reaction_count() && ragdoll_has(&a), "muscle effort ends without losing the corpse");
        return result;
    };
    check(config_fatal_reactions(), "existing EnemyReactions users get fatal reactions by default");
    Finish chest = finish(kTorso, 21.25f);
    Finish pelvis = finish(kPelvis, 21.25f);
    Finish moving = finish(kTorso, 5, true);
    check(chest.steps == 1 && moving.steps == 1, "a supported enemy can finish exactly one catch step");
    check(pelvis.drop > .06f && pelvis.duration > chest.duration, "a pelvic wound lets the knees yield");
    check(finish(kTorso, 34).duration < chest.duration, "higher impact leaves less usable effort");
    check(finish(kTorso, 36).duration == 0 && finish(kHead, 5).duration == 0,
          "a heavy blow or head shot immediately cuts all effort");

    ragdoll_drop_all();
    g_platform = true;
    upright(a, 0, 3.8f);
    a.top[10] += g_platformHeight;
    check(ragdoll_react(&a, kTorso, nullptr, back, 21.25f, 8, 3), "fatal torso hit in midair");
    a.alive_dead = true;
    check(ragdoll_spawn(&a, 0), "death above the lower floor");
    ReactionState falling{};
    RagdollState fall{};
    for (int j = 0; j < frames(1.0f); ++j) {
        reaction_frame(1, dt);
        if (ragdoll_reaction_state(&a, &falling))
            check(!falling.contacts && !falling.steps && falling.elapsed < .13f, "no support or step in midair");
    }
    check(!ragdoll_reaction_count() && ragdoll_state(&a, &fall) && fall.pelvis[1] < kFloor + 1,
        "an unsupported body falls to the floor below");
    g_platform = false;

    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\nFatalReactions=0\r\n");
    config_load(path);
    Finish legacy = finish(kTorso, 21.25f);
    check(!config_fatal_reactions() && fabsf(legacy.duration - .55f) < dt + .02f,
        "opt-out retains the 1.7.0 chest fade");
}

static void check_reactions(const wchar_t* path) {
    int saved = g_weapon;
    bool level = g_level_on, quiet = g_quiet;
    g_level_on = g_quiet = true;
    check_boss_blasts(path);
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n[Knockdown]\r\nEnabled=1\r\nGrenadeBlastEnemies=1\r\n"
        "[Bosses]\r\nBlastKnockdowns=1\r\n");
    config_load(path);
    g_weapon = 3;
    const float dir[] = {0, 0, -1}, forward[] = {0, 0, 1};
    const float point[] = {-0.03f, kFloor + 1.12f, 0.12f};
    const float dt = 1.0f / g_fps;
    check_combat_balance(dt);
    check_step_injuries(dt);
    check_boss_reactions(dt);
    Actor& a = g_actor[1];
    ReactionState s{};
    RagdollState body{};
    auto reset = [&]() {
        ragdoll_drop_all();
        upright(a);
    };
    auto hit = [&](float speed) {
        check(ragdoll_react(&a, kTorso, point, dir, speed, 9, 3), "physical enemy activated");
    };
    reset();
    a.target = false;
    check(!ragdoll_react(&a, kTorso, point, dir, 10, 5, 3), "ignore non-targets");
    for (float scale : {1.0f, 0.25f}) {
        for (float speed : {0.0f, 9.0f, 21.25f, 51.25f, 87.5f}) {
            reset();
            hit(speed);
            bool fell = false, stable = false, oneFoot = false, fired = false;
            float grip = 1, slip = 0, retreat = 0, elapsed = 0;
            int steps = 0;
            for (int j = 0; j < frames(5 / scale); ++j) {
                reaction_frame(1, dt * scale);
                elapsed = (j + 1) * dt * scale;
                if (ragdoll_downed(&a)) {
                    fell = true;
                    continue;
                }
                if (!ragdoll_reaction_state(&a, &s))
                    break;
                check(ragdoll_state(&a, &body) && isfinite(body.max_speed) &&
                    isfinite(body.pelvis[1]), "finite driven pose");
                stable |= s.contacts == 3;
                oneFoot |= s.contacts == 1 || s.contacts == 2;
                steps = s.steps;
                slip = s.support_slip;
                retreat = fminf(retreat, body.pelvis[2]);
                if (s.reach > 0.9f && s.hand == kHandL && s.wound == kTorso) {
                    grip = fminf(grip, s.hand_gap);
                    fired |= s.firing == 1;
                }
            }
            printf("reaction speed %.2f rate %.2f steps %d slip %.3f m wrist %.3f m retreat %.3f m root %.3f m fell %d time %.2f\n",
                speed, scale, steps, slip, grip, retreat, a.top[11], fell, elapsed);
            check(!ragdoll_state(&a, &body) && !a.alive_dead && !ragdoll_reaction_count(), "return to living AI");
            check(stable, "reaction finds support before a step or fall");
            if (speed <= 21.25f)
                check(!fell, "braced enemy stays upright after a light hit");
            if (speed >= 87.5f)
                check(fell, "a sniper hit overcomes this stance");
            // Near the tipping point a different contact time can change
            // the outcome. Validate the recovery path the body took.
            if (!fell) {
                check(grip < 0.08f && fired, "wrist approaches the wound while a steady pistol can fire");
                check(slip < 0.025f && elapsed >= 1.0f && elapsed < 1.4f, "ground friction and game-time recovery");
                if (speed > 15)
                    check(oneFoot && steps > 0 && retreat < -0.12f && a.top[11] < -0.06f,
                        "a lifted foot plants behind the body and moves the game root");
                else
                    check(steps == 0 && fabsf(a.top[11]) < 0.12f, "no involuntary walking at rest");
            } else
                check(elapsed > 2.5f, "fall continues into a full recovery");
        }
    }

    for (int weapon : {4, 7}) {
        reset();
        g_weapon = weapon;
        hit(8);
        bool covered = false, returned = false;
        for (int j = 0; j < frames(1.4f); ++j) {
            reaction_frame(1, dt);
            if (!ragdoll_reaction_state(&a, &s))
                break;
            if (s.reach > 0.8f) {
                check(!(s.firing & 2) && (weapon == 4 || !s.firing), "guard hand cannot fire or support a long gun");
                covered |= s.hand == kHandL && s.hand_gap < 0.1f && (weapon == 7 || s.firing == 1);
            }
            returned |= s.elapsed > .80f && s.firing == 1;
        }
        check(covered, "both occupied hands still allow covering a wound");
        check(weapon != 7 || returned, "long gun waits for the physical grip to return");
    }
    g_weapon = 3;
    reset();
    hit(21.25f);
    for (int j = 0; j < frames(0.2f); ++j)
        reaction_frame(1, dt);
    check(ragdoll_knock(&a, dir, 5, 0) && ragdoll_downed(&a) && !ragdoll_reacting(&a),
        "contact knockdown interrupts a step");
    reset();
    hit(18);
    const float blast[] = {0, kFloor, 1};
    check(ragdoll_blast_knock(&a, blast, 1) && ragdoll_downed(&a), "grenade interrupts a live reaction");

    reset();
    hit(87.5f);
    for (int j = 0; j < frames(1.95f); ++j)
        reaction_frame(1, dt);
    check(ragdoll_downed(&a), "survivor getting up");
    check(!ragdoll_react(&a, kLoLegL, nullptr, dir, 21.25f, 5, 3), "light leg hit during rise reserved for possible death");
    for (int j = 0; j < frames(2.4f); ++j)
        reaction_frame(1, dt);
    check(!ragdoll_downed(&a), "a glancing hit cannot lock an enemy in repeated get-ups");

    reset();
    hit(87.5f);
    for (int j = 0; j < frames(1.95f); ++j)
        reaction_frame(1, dt);
    hit(21.25f);
    check(ragdoll_downed(&a) && ragdoll_state(&a, &body), "bullet interrupts an ongoing rise");
    float interrupted = body.max_speed;
    a.alive_dead = true;
    check(ragdoll_spawn(&a, 0) && ragdoll_state(&a, &body) && fabsf(interrupted - body.max_speed) < .001f,
        "death after an interrupted rise keeps the last impulse once");

    for (int scene = 0; scene < 5; ++scene) {
        reset();
        hit(scene < 2 ? 18 : 87.5f);
        if (scene >= 3)
            for (int j = 0; j < frames(1.5f) && !ragdoll_downed(&a); ++j)
                reaction_frame(1, dt);
        float when = scene == 3 ? 0.12f : scene == 4 ? 1.15f : 0;
        for (int j = 0; j < frames(when); ++j)
            reaction_frame(1, dt);
        if (when)
            check(ragdoll_downed(&a), "shot survivor is still down before transfer");
        a.alive_dead = true;
        check(ragdoll_spawn(&a, 0) && ragdoll_has(&a) && !ragdoll_downed(&a), "instant gameplay death");
        bool fade = ragdoll_reaction_state(&a, &s) && s.dying && !s.firing;
        check(fade == (scene < 2), "only a mild fatal torso hit allows a physical follow-through");
        if (scene == 1) {
            ragdoll_corpse_hit(&a, kHead, dir, 3);
            check(!ragdoll_reaction_count(), "a head impact stops a dying step immediately");
        }
        for (int j = 0; j < frames(1.1f); ++j)
            ragdoll_advance(dt);
        check(!ragdoll_reaction_count() && ragdoll_has(&a), "no get-up after death");
    }

    // Only the visible moving character inherits the previous frame's speed.
    reset();
    Actor& other = g_actor[2];
    upright(other, 2);
    ragdoll_observe(&a);
    ragdoll_observe(&other);
    float place[12];
    memcpy(place, a.top, sizeof place);
    draw(1, place);
    memcpy(place, other.top, sizeof place);
    draw(2, place);
    ragdoll_advance(dt);
    memcpy(place, a.top, sizeof place);
    place[9] += 1.3f * dt;
    draw(1, place);
    memcpy(place, other.top, sizeof place);
    draw(2, place);
    hit(0);
    check(ragdoll_state(&a, &body) && body.max_speed > .5f && body.max_speed < .62f,
        "moving body carries measured travel within the catch step's reach");
    check(ragdoll_react(&other, kTorso, nullptr, dir, 0, 9, 3) && ragdoll_state(&other, &body) &&
        body.max_speed < .01f && ragdoll_reaction_count() == 2, "independent stationary body");
    a.alive_dead = true;
    ragdoll_advance(dt);
    check(!ragdoll_reacting(&a) && ragdoll_reacting(&other), "a stale owner releases only its own slot");

    // A hit on the second visible frame must carry the runner's speed
    // even in bullet time. A second draw in either frame adds no motion.
    for (float interval : {1.f / 360, .2f / 60, .2f / 360}) {
        reset();
        ragdoll_observe(&a);
        memcpy(place, a.top, sizeof place);
        draw(1, place);
        draw(1, place);
        ragdoll_advance(interval);
        place[9] += 1.3f * interval;
        draw(1, place);
        draw(1, place);
        hit(0);
        check(ragdoll_state(&a, &body) && body.max_speed > .5f && body.max_speed < .62f,
            "two distinct short frames supply a velocity despite repeated draws");
    }

    g_wall_z = -0.36f;
    reset();
    g_level_on = false; // no render scene yet in the bullet hook
    hit(30);
    g_level_on = true;
    for (int j = 0; j < frames(.55f); ++j)
        reaction_frame(1, dt);
    check(a.top[11] > g_wall_z + .12f && ragdoll_state(&a, &body) && body.pelvis[2] > g_wall_z,
        "a wall obstructs retreat, including the game root");
    g_wall_z = 0;
    g_edge_z = 0.20f;
    reset();
    check(ragdoll_react(&a, kTorso, nullptr, forward, 50, 9, 3), "edge hit");
    for (int j = 0; j < frames(1.1f); ++j)
        reaction_frame(1, dt);
    check(a.top[11] < g_edge_z && ragdoll_downed(&a), "no step onto empty space at a ledge");
    g_edge_z = 60.0f;
    for (int count : {1, 2, 6, 24})
        reaction_cost(count, dt);
    check_fatal_motion(path, dt);
    ragdoll_drop_all();
    check(!ragdoll_reaction_count(), "level reset releases all muscle controllers");
    g_level_on = level;
    g_quiet = quiet;
    g_weapon = saved;
    write_ini(path, "");
    config_load(path);
}
