// The same shot on fresh targets, sampled before the first gravity step.
// Changing the menu must affect the next hit without reloading the INI.
static float live_shot(int index, float height = 0) {
    Actor& a = g_actor[index];
    make_actor(a);
    float home[12];
    placement_at(0, 2.f * index, kFloor + height, -23.905f, home);
    memcpy(a.top, home, sizeof home);
    g_eye[0] = home[9];
    g_eye[1] = kFloor + height + 1.3f;
    g_eye[2] = -20.f;
    g_weapon = 3;
    policy_on_bullet(&a, game_player(), 0, 100, 5, 0, "Torso");
    policy_on_death(&a);
    draw(index, home);
    RagdollState state = {};
    check(ragdoll_state(&a, &state) && state.built, "live settings shot created a body");
    return state.vertical_speed;
}

static void live_impulse(float normal) {
    ragdoll_drop_all();
    check(config_menu_set(MENU_BERETTA, .5f) && config_menu_set(MENU_IMPULSE_ENABLED, 0),
        "disable extra pushes with the custom multipliers in place");
    check(fabsf(live_shot(0, 2.f)) < .001f, "a fatal shot adds no push");
    Actor& a = g_actor[0];
    RagdollState before = {}, after = {};
    check(ragdoll_state(&a, &before) && before.max_speed < .001f, "body starts at rest");
    const float center[] = {before.pelvis[0], before.pelvis[1], before.pelvis[2] - .4f};
    policy_on_bullet(&a, game_player(), 1, 0, 9, 0, "Torso");
    g_weapon = 2;
    for (int kind : {BLAST_MELEE, BLAST_FIRE, BLAST_EXPLOSION}) {
        int source = policy_before_explosion(kind, nullptr);
        policy_after_explosion(kind, source, center, 5.f);
    }
    check(ragdoll_state(&a, &after) && after.max_speed < .001f, "corpse hits and nearby waves add no push");
    for (int i = 0; i < frames(.1f); ++i)
        ragdoll_advance(1.f / g_fps);
    check(ragdoll_state(&a, &after) && after.vertical_speed < -.1f && after.pelvis[1] < before.pelvis[1],
        "gravity still pulls the body down");
    check(config_menu_set(MENU_ENEMIES, 1) && config_menu_set(MENU_OBJECT_ENEMIES, 1),
        "enable independent wound and explosion settings");
    upright(g_actor[1], 0, 2);
    policy_on_bullet(&g_actor[1], &g_barrel, 0, 80, 8, 4, "");
    knock_draw(g_actor[1].top, g_actor[1].top);
    check(!ragdoll_downed(&g_actor[1]), "a barrel adds no blast knockdown with impulses off");
    g_weapon = 3;
    policy_on_bullet(&g_actor[1], game_player(), 0, 80, 8, 0, "Torso");
    check(ragdoll_reacting(&g_actor[1]), "a living enemy still reacts to the wound");
    ragdoll_drop_all();
    check(config_menu_set(MENU_ENEMIES, 0) && config_menu_set(MENU_OBJECT_ENEMIES, 0) &&
        config_menu_set(MENU_IMPULSE_ENABLED, 1), "restore pushes");
    check(fabsf(live_shot(0) * 2 - normal) < .001f, "restored All and Beretta multipliers affect the next shot");
    ragdoll_drop_all();
}

static void live_settings(const wchar_t* path) {
    RagdollWorldState initial = {};
    ragdoll_apply_settings();
    check(!ragdoll_world_state(&initial), "menu before the level keeps physics lazy");
    DWORD_PTR mask = 0, system = 0;
    int available = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &mask, &system))
        for (; mask; mask &= mask - 1) ++available;
    const int limit = available >= 4 ? 2 : available == 3 ? 1 : 0;
    const int choices[] = {0, 1, 2, -1, 0};
    int changes = 0, busy = 0, reacting = 0;
    mixed_profile(path, 7, [&](int frame) {
        if (changes == std::size(choices) || frame != frames(.84f + .15f * changes))
            return;
        const int request = choices[changes++];
        const float gravity = .7f + .1f * changes;
        RagdollWorldState before = {}, after = {};
        RagdollState body = {}, same = {};
        check(ragdoll_world_state(&before) && ragdoll_state(&g_actor[0], &body) && body.built,
            "live change has a simulated target");
        const int reactions = ragdoll_reaction_count();
        check(ragdoll_has_falls() == (reactions > 0), "include unfinished fatal reactions, ignore ordinary corpses");
        busy += before.active >= 6 * RAGDOLL_PARTS;
        reacting += reactions > 0;
        check(config_menu_set(MENU_WORKERS, float(request)) && config_menu_set(MENU_GRAVITY, gravity),
            "save workers and gravity through the menu");
        ragdoll_apply_settings();
        check(ragdoll_world_state(&after) && before.world == after.world &&
            before.bodies == after.bodies && before.active == after.active, "keep world and active bodies");
        check(ragdoll_state(&g_actor[0], &same) && same.built &&
            !memcmp(same.pelvis, body.pelvis, sizeof body.pelvis) && same.vertical_speed == body.vertical_speed &&
            same.max_speed == body.max_speed && ragdoll_reaction_count() == reactions,
            "a pause preserves pose, momentum and active reactions");
        check(config_workers() == request && after.workers == (request < 0 ? limit : std::min(request, limit)),
            "actual worker count follows the menu and process affinity");
        check(fabsf(after.gravity_y + 9.81f * gravity) < .0001f, "gravity changes without another spawn");
        printf("live settings: requested %d, workers %d, gravity %.2f, active %u, reactions %d\n",
            request, after.workers, after.gravity_y, after.active, reactions);
    });
    check(changes == std::size(choices) && busy && reacting, "all worker modes and a change under load");

    check(config_menu_set(MENU_ENEMIES, 0) && config_menu_set(MENU_IMPULSE_ID, 1) &&
        config_menu_set(MENU_WEIGHT, 1), "prepare plain bullet impulses");
    float normal = live_shot(0);
    check(config_menu_set(MENU_WEIGHT, 2), "double weight");
    float heavy = live_shot(1);
    check(config_menu_set(MENU_IMPULSE_ID, 2), "double all impulses");
    float restored = live_shot(2);
    check(config_menu_set(MENU_BERETTA, 0), "turn off one weapon impulse");
    float off = live_shot(3);
    check(normal > .01f && fabsf(heavy * 2 - normal) < .001f && fabsf(normal - restored) < .001f &&
        fabsf(off) < .001f && config_push(5) == 2, "live global, per-weapon and weight multipliers");
    printf("live shot vertical speeds %.3f, %.3f, %.3f, %.3f\n", normal, heavy, restored, off);
    check(!ragdoll_has_falls(), "plain bullet deaths do not require fall handling");
    live_impulse(normal);

    const float push[] = {0, 0, 1};
    upright(g_actor[4]);
    check(config_menu_set(MENU_KNOCK, 1) && ragdoll_knock(&g_actor[4], push, 4, 0),
        "start an enemy fall");
    check(config_menu_set(MENU_KNOCK, 0) && ragdoll_has_falls() && ragdoll_downed(&g_actor[4]),
        "disabling the last trigger preserves a fall");
    for (int i = 0; i < frames(6.f) && ragdoll_has_falls(); ++i)
        reaction_frame(4, 1.f / g_fps);
    check(!ragdoll_has_falls() && !ragdoll_downed(&g_actor[4]), "finish the last fall after disabling knockdown");
    ragdoll_drop_all();

    // Pausing between a grenade's waves can leave an unrelated barrel
    // explosion queued for another character in the same room.
    for (int disabled : {MENU_OBJECT_ENEMIES, MENU_BLAST_ENEMIES, MENU_KNOCK_MASTER}) {
        const bool weapon = disabled == MENU_BLAST_ENEMIES;
        Actor& a = g_actor[4];
        Actor& b = g_actor[5];
        upright(a);
        upright(b, 3);
        a.target = b.target = true;
        check(config_menu_set(MENU_BLAST_ENEMIES, 1) && config_menu_set(MENU_OBJECT_ENEMIES, 1),
            "enable both blast types");
        knock_blast(&a, nullptr, 2.5f, &a, weapon);
        knock_blast(&b, nullptr, 2.5f, &b, !weapon);
        check(config_menu_set(disabled, 0), "disable one blast type or all knockdowns");
        knock_apply_settings();
        check(config_menu_set(disabled, 1), "re-enable before draw without replaying cancelled hits");
        knock_apply_settings();
        knock_blast_finish(&a);
        knock_blast_finish(&b);
        knock_draw(a.top, a.top);
        knock_draw(b.top, b.top);
        check(!ragdoll_downed(&a) && !!ragdoll_downed(&b) == (disabled != MENU_KNOCK_MASTER),
            "cancel only disabled blasts before draw");
        knock_reset();
        ragdoll_drop_all();
    }
}
