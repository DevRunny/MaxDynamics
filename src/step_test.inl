static void check_step_injuries(float dt) {
    Actor& a = g_actor[1];
    const float forward[] = {0, 0, 1}, back[] = {0, 0, -1};
    ReactionState state{};

    // The full catch would put the toe beyond the edge. There is still
    // enough room for a shorter step, followed by support on both feet.
    ragdoll_drop_all();
    upright(a);
    g_edge_z = 0.36f;
    check(ragdoll_react(&a, kTorso, nullptr, forward, 21.25f, 7, 3), "short step at a ledge");
    bool planted = false;
    int options = 0;
    for (int j = 0; j < frames(0.75f); ++j) {
        reaction_frame(1, dt);
        if (!ragdoll_reaction_state(&a, &state))
            break;
        options = state.fallback_steps;
        planted |= options && state.steps > 0 && state.contacts == 3;
    }
    check(planted && a.top[11] < g_edge_z && !ragdoll_downed(&a),
          "a shorter catch step finds support before the edge");
    g_edge_z = 60.0f;

    // The first step is short of a stair. The next one must clear the
    // riser and actually establish contact on its upper surface.
    ragdoll_drop_all();
    upright(a, 0, 2.39f);
    auto oldMesh = g_profile_triangles;
    g_profile_triangles = [](void*, float* out, int capacity) {
        const float y = kFloor, h = y + .157f, e = 2.7f, r = 30;
        const float mesh[] = {
            -r,y,-r, -r,y,r,  r,y,r,  -r,y,-r, r,y,r, r,y,-r,
            -r,h,e,  -r,h,r,  r,h,r,  -r,h,e,  r,h,r, r,h,e,
            -r,y,e,   r,h,e,  r,y,e,  -r,y,e, -r,h,e, r,h,e
        };
        if (capacity < 6)
            return 0;
        memcpy(out, mesh, sizeof mesh);
        return 6;
    };
    check(ragdoll_react(&a, kTorso, nullptr, forward, 21.25f, 7, 3), "step onto a stair");
    bool climbed = false;
    for (int j = 0; j < frames(0.84f); ++j) {
        reaction_frame(1, dt);
        if (!ragdoll_reaction_state(&a, &state))
            break;
        for (int foot : {kFootR, kFootL}) {
            if (!(state.contacts & (foot == kFootR ? 1 : 2)))
                continue;
            float m[12];
            world_of(a, node_index(kBoneName[foot]), m);
            climbed |= m[10] > kFloor + 0.20f && m[11] > 2.77f;
        }
    }
    check(climbed && !ragdoll_downed(&a), "a supporting foot landed on the higher tread");
    g_profile_triangles = oldMesh;

    for (int side : {0, 1}) {
        ragdoll_drop_all();
        upright(a);
        float knee[] = {side ? -0.125f : 0.125f, kFloor + 0.48f, 0.08f};
        check(ragdoll_react(&a, side ? kLoLegL : kLoLegR, knee, back, 9.0f, 8, 3),
              "isolated knee hit");
        float minLoad = 1.0f;
        for (int j = 0; j < frames(0.35f); ++j) {
            reaction_frame(1, dt);
            if (!ragdoll_reaction_state(&a, &state))
                break;
            float total = state.leg_load[0] + state.leg_load[1];
            check(fabsf(total - float(state.contacts != 0)) < 0.0001f,
                  "effort is conserved across all supporting feet");
            for (int foot : {0, 1})
                check((state.contacts & (1 << foot)) || state.leg_load[foot] == 0,
                      "an airborne foot cannot carry weight");
            if (state.contacts == 3)
                minLoad = fminf(minLoad, state.leg_load[side]);
        }
        check(minLoad < 0.42f && minLoad > 0.3f && !ragdoll_downed(&a),
              "a wounded leg yields load to its healthy counterpart");
    }

    ragdoll_drop_all();
    upright(a);
    check(ragdoll_react(&a, kUpArmL, nullptr, back, 9.0f, 8, 3), "wound left shoulder");
    check(ragdoll_reaction_state(&a, &state) && state.arm_loss[0] == 0 && state.arm_loss[1] > 0.25f,
          "shoulder weakness is local to the hit side");
    float initial = state.arm_loss[1];
    for (int j = 0; j < frames(0.85f); ++j)
        reaction_frame(1, dt);
    check(!ragdoll_reacting(&a) && !ragdoll_downed(&a), "limb injury does not prolong combat suppression");
    upright(a);
    check(ragdoll_react(&a, kTorso, nullptr, back, 5.0f, 5, 3) && ragdoll_reaction_state(&a, &state) &&
          state.arm_loss[1] < initial && state.arm_loss[1] > 0.15f && state.arm_loss[0] == 0,
          "later hits inherit partially recovered effort limits");
    float remaining = state.arm_loss[1];
    for (int j = 0; j < frames(5.0f); ++j)
        reaction_frame(1, dt);
    upright(a);
    check(ragdoll_react(&a, kTorso, nullptr, back, 5.0f, 5, 3) && ragdoll_reaction_state(&a, &state) &&
          state.arm_loss[1] == 0, "full recovery in game time");
    ragdoll_drop_all();
    printf("catch step alternatives %d, shoulder injury %.3f -> %.3f -> %.3f\n",
           options, initial, remaining, state.arm_loss[1]);
}
