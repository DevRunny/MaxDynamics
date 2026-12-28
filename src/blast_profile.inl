// Optional benchmark: ragdoll_test.exe <fps> blast-profile. Compare pose
// checksums across builds at the same FPS. Profiling never changes the
// physics step or samples the clock to decide when to fire or stop.
namespace {
// Run after the first scene has initialized Jolt's allocator.
static void check_level_indices() {
    using namespace JPH;
    TriangleList triangles;
    for (int n = -128; n < 128; ++n) {
        float x = n * .0625f + .03125f;
        Float3 a(x, 0, 0), b(x, 0, .25f), c(x + .0625f, 0, 0);
        triangles.push_back(Triangle(a, b, c, n & 1, n + 128));
        triangles.push_back(Triangle(c, b, Float3(x + .0625f, 0, .25f)));
    }
    auto verify = [&]() {
        VertexList a, b;
        IndexedTriangleList i, j;
        Indexify(triangles, a, i);
        level::index_mesh(triangles, b, j);
        check(a == b && i == j, "optimized level vertices, indices and face data match Jolt");
    };
    verify();
    // Close but distinct points on opposite sides of a cell boundary and
    // a transitive weld. A partially built fast result must be discarded.
    for (float x : {-.03130f, -.03122f, -.03114f})
        triangles.push_back(Triangle(Float3(x, 0, 0), Float3(x, 1, 0), Float3(x, 0, 1)));
    verify();
    for (int n = 0; n < 120; ++n) {
        float y = .0002f * n;
        triangles.push_back(Triangle(Float3(99999.f, y, 0), Float3(99999.f, y, 1), Float3(99998.f, y, 0)));
    }
    verify();
}

struct BlastRoom {
    std::vector<float> triangles;

    void surface(V corner, V u, V v, int width, int height) {
        auto at = [&](int x, int y) { return corner + u * float(x) + v * float(y); };
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                V a = at(x, y), b = at(x + 1, y), c = at(x + 1, y + 1), d = at(x, y + 1);
                for (V p : {a, b, c, a, c, d})
                    triangles.insert(triangles.end(), {p.x, p.y, p.z});
            }
    }

    // Same size and floor for every query. Vary the upper walls and ceiling
    // so comparing only the count or a prefix cannot identify a mesh.
    void build(float height) {
        triangles.clear();
        const V x = {.75f, 0, 0}, z = {0, 0, .75f}, up = {0, height / 4, 0};
        surface({-9, kFloor, -9}, z, x, 24, 24);
        surface({-9, kFloor, -9}, x, up, 24, 4);
        surface({9, kFloor, -9}, z, up, 24, 4);
        surface({9, kFloor, 9}, x * -1, up, 24, 4);
        surface({-9, kFloor, 9}, z * -1, up, 24, 4);
        surface({-9, kFloor + height, -9}, x * 3, z * 3, 8, 8);
    }
};

static BlastRoom blastRooms[std::size(g_actor)];
static int blastVariants, blastScans;
static int blast_triangles(void* actor, float* out, int capacity) {
    int slot = int(static_cast<Actor*>(actor) - g_actor);
    const auto& mesh = blastRooms[slot % blastVariants].triangles;
    int count = int(mesh.size() / 9);
    if (count > capacity)
        return 0;
    ++blastScans;
    memcpy(out, mesh.data(), mesh.size() * sizeof(float));
    return count;
}

struct BlastTimes {
    std::vector<double> samples;
    void print(const char* label) {
        if (samples.empty())
            return;
        std::sort(samples.begin(), samples.end());
        double sum = 0;
        for (double t : samples)
            sum += t;
        printf("  %-10s %4d frames, avg %.4f p95 %.4f max %.4f ms\n", label, int(samples.size()),
            sum / samples.size(), samples[(95 * samples.size() - 1) / 100], samples.back());
    }
};

static void blast_scene(int count, int variants, bool movingCab = false) {
    ragdoll_drop_all();
    blastVariants = variants;
    blastScans = 0;
    for (int k = 0; k < variants; ++k)
        blastRooms[k].build(6 + .125f * (count + variants + k));
    float home[std::size(g_actor)][12];
    for (int k = 0; k < count; ++k) {
        float yaw = 6.2831853f * k / count;
        make_actor(g_actor[k]);
        placement_at(yaw, 2.45f * sinf(yaw), kFloor, 2.45f * cosf(yaw), home[k]);
        memcpy(g_actor[k].top, home[k], sizeof home[k]);
    }
    if (movingCab) {
        g_cab = {};
        g_cab.driver = &g_actor[count - 1];
        g_cab.sample.key = &g_cab;
        cab_shape(1, &g_cab.sample);
        placement_at(1.57079633f, 10, kFloor + 7.075f, 0, home[count - 1]);
        memcpy(g_cab.driver->top, home[count - 1], 48);
        memcpy(g_cab.sample.world, home[count - 1], 48);
    }
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    auto now = [&]() {
        LARGE_INTEGER stamp;
        QueryPerformanceCounter(&stamp);
        return stamp.QuadPart * (1000.0 / hz.QuadPart);
    };
    auto drawAll = [&]() {
        for (int k = 0; k < count; ++k)
            draw(k, home[k]);
    };
    double start = now();
    for (int k = 0; k < count; ++k)
        check(ragdoll_spawn(&g_actor[k], 0) != 0, "blast profile spawns the full crowd");
    double spawned = now();
    draw(0, home[0]);
    double cold = now();
    for (int k = 1; k < count; ++k)
        draw(k, home[k]);
    double ready = now();
    check(blastScans == count - int(movingCab), "only bodies on the ground request a level mesh");
    printf("blast %d bodies, %d meshes x %d triangles: spawn %.3f ms, first draw %.3f ms "
        "(cold %.3f, remaining %.3f)\n", count, variants, int(blastRooms[0].triangles.size() / 9),
        spawned - start, ready - spawned, cold - spawned, ready - cold);

    poseChecksum = 2166136261u;
    record_frame(count);
    BlastTimes waves, active, drawTime, asleep, total;
    int moving = count, sleepAt = -1;
    const int end = frames(9);
    // At 25 FPS a body in the packed ring can still be settling at
    // 9 seconds. Keep the same timing and pose window for comparisons,
    // then verify that even the last body goes to sleep on its own.
    const int limit = count == 24 ? frames(15) : end;
    for (int frame = 0; frame < limit; ++frame) {
        if (frame >= end && !moving && !asleep.samples.empty())
            break;
        bool fire = frame == 0 || frame == frames(1) || frame == frames(2);
        double before = now();
        if (fire) {
            float center[] = {frame == 0 ? 0.f : frame == frames(1) ? 2.f : -2.f, kFloor + .08f, 0};
            for (float radius : {5.f, 10.f}) {
                int weapon = policy_before_explosion(BLAST_EXPLOSION, nullptr);
                policy_after_explosion(BLAST_EXPLOSION, weapon, center, radius);
            }
        }
        if (movingCab) {
            float t = (std::min)(1.0f, (frame + 1) / (5 * g_fps));
            home[count - 1][9] = g_cab.sample.world[9] = 10 - 20 * t*t*(3 - 2*t);
        }
        double step = fire ? now() : before;
        ragdoll_advance(1 / g_fps);
        double posed = now();
        drawAll();
        double after = now();
        if (frame < end) {
            if (fire)
                waves.samples.push_back(step - before);
            (moving || fire ? active : asleep).samples.push_back(posed - step);
            drawTime.samples.push_back(after - posed);
            total.samples.push_back(after - before);
            record_frame(count);
        } else if (!moving)
            asleep.samples.push_back(posed - step);
        check(ragdoll_count(&moving) == count, "explosions retain all bodies");
        if (fire)
            check(moving > 0, "a repeated blast wakes bodies");
        if (!moving && sleepAt < 0 && frame >= frames(2))
            sleepAt = frame + 1;
    }
    waves.print("explosions");
    active.print("physics");
    drawTime.print("draw");
    asleep.print("sleep");
    total.print("combined");
    printf("  scans %d, asleep at %.3f s, %d moving, pose check %08x\n",
        blastScans, sleepAt / g_fps, moving, poseChecksum);
    check(!moving && !asleep.samples.empty(), "the blast scene reaches sleep");
    if (movingCab) {
        RagdollState driver{};
        check(!g_cab.scans && !g_cab.follows && !g_cab.shifts &&
            ragdoll_state(g_cab.driver, &driver) && driver.pelvis[1] > kFloor + 7 &&
            fabsf(driver.pelvis[0] + 10) < 1, "the moving cab stays independent during crowd explosions");
        g_cab = {};
    }
    for (int k = 0; k < count - int(movingCab); ++k) {
        RagdollState state{};
        check(ragdoll_state(&g_actor[k], &state) && state.built && state.lowest > -.10f &&
            state.pelvis[1] < kFloor + 1 && state.max_gap < .05f, "blast survivors stay on the mesh and intact");
    }
    ragdoll_drop_all();
}

static void blast_profile() {
    g_quiet = g_level_on = profiling = true;
    g_profile_triangles = blast_triangles;
    for (int count : {6, 14, 24})
        for (int variants : {1, 3, count})
            blast_scene(count, variants);
    puts("blast with moving cab");
    blast_scene(24, 3, true);
    g_profile_triangles = nullptr;
}
} // namespace
