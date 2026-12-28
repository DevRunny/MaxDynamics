static void check_near_misses(const wchar_t* path) {
    const bool level = g_level_on, quiet = g_quiet;
    const float dt = 1.f / g_fps;
    g_quiet = g_level_on = true;
    Actor& a = g_actor[1];
    float home[12], head[12], side, shown = 0;
    auto setup = [&](bool boss = false) {
        ragdoll_drop_all();
        testDoor = {};
        g_wall_z = 0;
        g_boss = boss ? &a : nullptr;
        upright(a);
        memcpy(home, a.top, sizeof home);
        world_of(a, node_index("Head"), head);
        ragdoll_observe(&a);
        draw(1, home);
        coverScans = 0;
        shown = 0;
    };
    auto round = [&](float x, float y, float z = 2.f, unsigned owner = 42) {
        float from[] = {head[9] + x, head[10] + y, -2}, to[] = {from[0], from[1], z};
        ragdoll_near_flight(from, to, owner);
    };
    auto advance = [&](int n) {
        for (int i = 0; i < n; ++i) {
            ragdoll_advance(dt);
            ragdoll_observe(&a);
            draw(1, home);
            ragdoll_near_draw(a.top);
            float drawn[12];
            world_of(a, node_index("Head"), drawn);
            shown = std::max(shown, dist(drawn + 9, head + 9));
            ragdoll_near_restore(a.top);
        }
        return ragdoll_near_state(&a, &side);
    };
    const int peak = frames(.08f) + 1;
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n");
    config_load(path);
    setup();
    Actor original = a;
    for (int i = 0; i < 10; ++i)
        round(-.18f - .01f * i, 0);
    float strong = advance(peak);
    check(strong > .5f && side < -.8f && coverScans == 1, "one left flinch and cover read for a volley");
    check(shown > .045f && shown < .10f, "a real pass visibly moves the head during the draw");
    float closeShift = shown;
    check(advance(frames(.04f)) > .90f * strong, "hold the lean long enough to read its direction");
    int moving;
    check(!ragdoll_count(&moving) && !ragdoll_reaction_count() && ragdoll_reaction_aim(&a, nullptr) < 0 &&
          !memcmp(a.node, original.node, sizeof a.node), "no physical rig, animation feedback or fire override on a miss");
    setup();
    round(.18f, 0);
    check(fabsf(advance(peak) - strong) < .001f && side > .8f, "a mirrored pass gives a mirrored reaction");
    setup();
    round(-.18f, 0);
    round(0, 0, head[11] - .04f);
    check(fabsf(advance(peak) - strong) < .001f && side < -.8f,
          "an approaching pellet does not hide a real pass");
    round(.18f, 0);
    ragdoll_near_reset();
    check(advance(peak) == 0, "a reload at the same address clears pending and visible reactions");
    setup();
    float shoulder[12];
    world_of(a, node_index("UpArm-R"), shoulder);
    round(shoulder[9] - head[9] + .24f, shoulder[10] - head[10]);
    check(advance(peak) > 0 && side > .8f, "a pass outside head range can graze a shoulder");
    setup();
    round(0, .34f);
    float weak = advance(peak);
    check(weak > 0 && weak < strong && fabsf(side) < .01f && shown > .025f && shown < closeShift,
          "an overhead pass visibly ducks without side lean and falls off with distance");
    setup();
    round(.46f, .02f);
    check(advance(peak) > .25f && shown > .02f && shown < closeShift,
          "a glancing pass at the edge of the head zone still shows on the model");
    setup();
    round(1.3f, 0);
    round(.18f, 0, 2, 1);
    check(advance(peak) == 0 && !coverScans, "ignore distant shots and the shooter's own round");
    setup();
    round(.18f, 0, -.26f);
    check(advance(peak) == 0, "a segment ending in open air is not a wall hit");
    setup();
    g_level_on = false;
    round(.18f, 0);
    check(advance(frames(.19f)) == 0 && coverScans <= 2, "missing cover cannot confirm a pass or rescan every frame");
    g_level_on = true;
    round(.18f, 0);
    check(advance(peak) > 0, "a failed cover lookup expires when the scene returns");
    setup();
    g_wall_z = .32f;
    round(.37f, .25f, .32f);
    check(advance(peak) > 0 && side > .8f, "a confirmed wall strike near the face is sufficient");
    setup();
    g_wall_z = -.25f;
    round(.18f, 0, -.25f);
    check(advance(peak) == 0, "the wall shields the target on its far side");
    setup();
    testDoor.key = &testDoor;
    placement_at(0, 0, head[10], -.25f, testDoor.world);
    testDoor.half[0] = .7f;
    testDoor.half[1] = 1.f;
    testDoor.half[2] = .04f;
    round(.18f, 0, -.29f);
    check(advance(peak) == 0, "closed door shields the target");
    testDoor.world[9] += 1.8f;
    round(.18f, 0);
    check(advance(peak) > 0, "moving door is not baked into static cover");
    setup();
    round(.18f, 0);
    ragdoll_near_hit(&a);
    round(-.18f, 0);
    check(advance(peak) == 0, "a real wound wins even between pellets");
    for (bool boss : {false,true}) {
        setup(boss);
        round(.18f, 0);
        check(advance(peak) > 0, "a new burst starts with a flinch");
        for (int i = 0; i < 7; ++i) {
            round(.18f, 0);
            float w = advance(frames(.08f));
            if (i >= 2)
                check(boss ? w == 0 : (w > .2f && w < strong * .7f), "burst holds only the ordinary guard");
        }
        check(coverScans <= 3, "nearby volleys reuse the cover neighbourhood");
        check(advance(frames(.42f)) == 0, "guard eases away in quiet time");
        round(-.18f, 0);
        check(advance(peak) > 0 && side < 0, "the next burst can come from the other side");
    }
    setup();
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\nNearMissReactions=0\r\n");
    config_load(path);
    round(.18f, 0);
    check(advance(peak) == 0 && !coverScans, "the near miss opt-out skips all cover queries");

    // Resume with an already observed opponent. Toggle off while one
    // flinch is drawn and a second pass is waiting for its cover check.
    check(config_menu_set_near(1) && config_near_miss_reactions(), "enable near misses after starting disabled");
    round(.18f, 0);
    check(advance(peak) > 0, "the first shot after enabling can trigger a flinch");
    original = a;
    ragdoll_near_draw(a.top);
    check(memcmp(a.node, original.node, sizeof a.node) != 0, "the flinch is still drawn when the menu opens");
    round(.05f, 0);
    check(config_menu_set_near(0) && !config_near_miss_reactions(), "disable near misses mid-burst");
    ragdoll_near_stop();
    check(!memcmp(a.node, original.node, sizeof a.node) && !ragdoll_near_state(&a, nullptr),
          "disabling restores the animated bones immediately");
    round(.05f, 0);
    check(config_menu_set_near(1) && config_enemy_reactions(), "resume without reloading the level");
    int scans = coverScans;
    ragdoll_near_draw(a.top);
    check(coverScans == scans, "old shots do not run a cover check after enabling");
    round(-.18f, 0);
    check(advance(peak) > 0 && side < -.8f, "a fresh shot uses the retained pose and its own direction");
    ragdoll_drop_all();
    g_boss = nullptr;
    g_level_on = level;
    g_quiet = quiet;
    write_ini(path, "");
    config_load(path);
    printf("near misses at %.0f FPS: left %.3f overhead %.3f visible travel %.4f m\n", g_fps, strong, weak, closeShift);
}
