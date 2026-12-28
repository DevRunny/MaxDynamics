// Run in a fresh process, just like blast-profile. The same paths, actor
// positions, event times and draw counts are used with any combination of
// the three switches. Timings include hit setup and the drop frame.
template<class BeforeStep>
static void mixed_profile(const wchar_t* path, int mask, BeforeStep before_step) {
    char text[256];
    sprintf_s(text, "[EnemyReactions]\r\nEnabled=1\r\nNearMissReactions=%d\r\nFatalReactions=%d\r\n"
        "[WeaponPhysics]\r\nEnabled=1\r\nHoldWeaponOnDeath=%d\r\n", mask & 1, !!(mask & 2), !!(mask & 4));
    write_ini(path, text);
    config_load(path);
    g_quiet = g_level_on = true;
    g_weapon = 3;
    constexpr int actors = 18, killed = 6;
    float home[actors][12];
    for (int i = 0; i < actors; ++i) {
        Actor& a = g_actor[i];
        upright(a, (i % 6 - 2.5f) * 1.4f, 1.7f * (i / 6));
        memcpy(home[i], a.top, sizeof a.top);
        ragdoll_observe(&a);
        draw(i, home[i]);
    }
    LARGE_INTEGER hz, start, end;
    QueryPerformanceFrequency(&hz);
    BlastTimes framesMs, passMs;
    int seen = 0, held = 0;
    for (int f = 0; f < frames(4.f); ++f) {
        QueryPerformanceCounter(&start);
        if (f < frames(1.7f) && !(f % frames(.08f))) {
            // Alternating automatic fire and eight-pellet volleys.
            const int pellets = f % (frames(.08f) * 3) ? 1 : 8;
            for (int col = 0; col < 6; ++col)
                for (int p = 0; p < pellets; ++p) {
                    const float x = home[col][9] + (col % 2 ? -.19f : .19f) + p * .01f;
                    float a[] = {x, kFloor + 1.61f, -2}, b[] = {x, a[1], 5};
                    ragdoll_near_flight(a, b, 42);
                }
        }
        if (f == frames(.8f)) {
            const float direction[] = {0, 0, -1}, speed[] = {0, .2f, .9f};
            for (int i = 0; i < killed; ++i) {
                Actor& a = g_actor[i];
                ragdoll_near_hit(&a);
                check(ragdoll_react(&a, kTorso, nullptr, direction, 16, 9, 3), "mixed profile hit");
                a.alive_dead = true;
                check(ragdoll_spawn(&a, 0), "mixed profile death");
                draw(i, home[i]);
                float wrist[12], pose[12];
                check(ragdoll_bone(&a, "Hand-R", nullptr, wrist), "mixed profile wrist");
                placement_at(0, wrist[9], wrist[10], wrist[11], pose);
                check(weapon_spawn(i, 3, pose, speed, &a), "mixed profile drop");
                held += weapon_grip(i, &a, 3, 0);
            }
        }
        if (f == frames(.96f) || f == frames(1.5f)) {
            float center[] = {0, kFloor + .08f, .6f};
            for (float radius : {5.f, 10.f}) {
                int weapon = policy_before_explosion(BLAST_EXPLOSION, nullptr);
                policy_after_explosion(BLAST_EXPLOSION, weapon, center, radius);
            }
        }
        before_step(f);
        ragdoll_advance(1.f / g_fps);
        for (int i = 0; i < actors; ++i) {
            Actor& a = g_actor[i];
            if (!a.alive_dead)
                ragdoll_observe(&a);
            draw(i, home[i]);
            ragdoll_near_draw(a.top);
            if (ragdoll_near_state(&a, nullptr) > 0)
                seen |= 1 << i;
            ragdoll_near_restore(a.top);
        }
        QueryPerformanceCounter(&end);
        double ms = (end.QuadPart - start.QuadPart) * (1000. / hz.QuadPart);
        framesMs.samples.push_back(ms);
        if (f < frames(.8f))
            passMs.samples.push_back(ms);
    }
    int moving = 0;
    check(ragdoll_count(&moving) == killed, "only actual deaths occupy ragdoll slots");
    check(held == ((mask & 4) ? killed : 0), "mixed profile exercises simultaneous death grips");
    check((mask & 1) ? seen == (1 << actors) - 1 : !seen, "all and only enabled near misses play");
    for (int i = 0; i < killed; ++i) {
        float pose[12];
        check(!weapon_gripped(i) && weapon_pose(i, pose), "blast leaves one loose gun per victim");
    }
    printf("mixed profile %d, %d actors, reaction mask %x, %d grips\n", mask, actors, seen, held);
    passMs.print("passes");
    framesMs.print("combined");
    ragdoll_drop_all();
}

static void mixed_profile(const wchar_t* path, int mask) {
    mixed_profile(path, mask, [](int) {});
}
