// Measure the outside of the actual colliders. A head or a shoe can be
// visibly embedded with every centre of mass still above the floor.
static void check_corpse_contacts() {
    g_level_on = g_quiet = true;
    const float dt = 1.0f / g_fps;
    Actor& a = g_actor[0];
    const float z = -23.905f;
    float home[12];
    RagdollState s{};
    auto advance = [&]() {
        ragdoll_advance(dt);
        draw(0, home);
        check(ragdoll_state(&a, &s) && s.built, "corpse remains physical");
    };
    enum Scene { Head, Foot, Hand, Corner, LateWall };
    for (Scene scene : {Head, Foot, Hand, Corner, LateWall}) {
        ragdoll_drop_all();
        if (scene == Head) {
            upright(a);
            a.alive_dead = true;
        } else
            make_actor(a);
        float yaw = scene == Head ? 3.5f : scene == Hand ? 1.5707963f : 0;
        g_level_on = scene != LateWall;
        g_wall_z = scene == Head ? 0 : z - (scene == Corner ? .7f : .15f);
        placement_at(yaw, 0, kFloor, scene == Head ? 0 : z, home);
        memcpy(a.top, home, sizeof home);
        check(ragdoll_spawn(&a, 0), "corpse at a surface");
        draw(0, home);
        if (scene == Head || scene == Corner) {
            float v[] = {0, 3, scene == Head ? -3.f : -18.f};
            ragdoll_hit(&a, kTorso, v, 15);
        }
        float low = 1, nearWall = 1;
        for (int i = 0; i < frames(6); ++i) {
            g_level_on = true;
            advance();
            low = fminf(low, s.bounds_min[1] - kFloor);
            if (g_wall_z && i * dt >= .3f)
                nearWall = fminf(nearWall, s.bounds_min[2] - g_wall_z);
        }
        float floorGap = s.bounds_min[1] - kFloor;
        float wallGap = g_wall_z ? s.bounds_min[2] - g_wall_z : 1;
        printf("  contact %d min %.4f wall %.4f resting %.4f %.4f awake %d\n",
            scene, low, nearWall, floorGap, wallGap, s.awake);
        check(low > -.035f && nearWall > -.035f, "a limb clears the wall and stays above the floor");
        check(!s.awake && floorGap > -.006f && floorGap < .015f && wallGap > -.006f,
            "resting skin clears both surfaces without floating");
        float before[3];
        memcpy(before, s.pelvis, sizeof before);
        for (int i = 0; i < frames(.5f); ++i)
            advance();
        check(!s.awake && dist(before, s.pelvis) < .0001f, "a sleeping corpse stays still");
        items(a);
    }

    // A barycentric tolerance of 1% on a long triangle extended this floor
    // far past the real lip. Keep the slab until the room is available.
    g_wall_z = 0;
    g_edge_z = z - .23f;
    dead_man(home);
    for (int i = 0; i < frames(3); ++i)
        advance();
    check(s.pelvis[1] > kFloor && s.bounds_min[1] > kFloor - .01f,
        "an adjacent floor cannot replace missing support");
    g_edge_z = 60;

    // At a room seam the floor under the spawn can be present in the
    // first view while the next half of the same floor is still missing.
    static int scans;
    scans = 0;
    g_profile_triangles = [](void*, float* out, int capacity) {
        float e = ++scans == 1 ? -23.8f : 20.0f;
        const float y = kFloor, r = 30;
        const float mesh[] = {
            -r,y,-r, -r,y,e, r,y,e, -r,y,-r, r,y,e, r,y,-r
        };
        if (capacity < 2)
            return 0;
        memcpy(out, mesh, sizeof mesh);
        return 2;
    };
    dead_man(home);
    const float across[] = {0, 0, 2};
    ragdoll_moving(&a, across);
    for (int i = 0; i < frames(4); ++i)
        advance();
    check(scans == 2 && s.bounds_min[1] >= kFloor - .006f,
        "recheck the missing side of a room seam exactly once");
    g_profile_triangles = nullptr;
    ragdoll_drop_all();
    printf("corpse contacts checked at %.0f FPS\n", g_fps);
}
