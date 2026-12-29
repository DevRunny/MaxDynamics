// Part of ragdoll.cpp. A miss affects the drawn pose only. Collect the best
// approach per opponent during flight, then check cover on the next draw,
// when the renderer has a scene to query. No Jolt bodies are needed.
namespace {
constexpr float kMissGap = .26f;
constexpr float kImpactRadius = .70f;
constexpr float kGuardEnd = .40f;
struct NearPass {
    Vec3 from = Vec3::sZero(), to = Vec3::sZero(), target = Vec3::sZero(), point = Vec3::sZero();
    float score = 0, pass = 0, age = 0;
};
struct NearReaction {
    void *actor = nullptr, *top = nullptr, *root = nullptr;
    NearPass pending;
    float quiet = 1, elapsed = 1, power = 0, side = 0, block = 0;
    bool boss = false, sampled = false;
};
NearReaction g_misses[kMaxMen];

// Only one diagnostic at a time. Read the transform the renderer cached
// before restoring the animated bones, without asking it to recompute it.
struct NearProbe {
    void *top = nullptr, *head = nullptr;
    Vec3 before = Vec3::sZero();
    float requested = 0;
} g_nearProbe;

// Reuse neighbourhoods across members of a group and across pellets.
// Static triangles have a short lifetime. Moving doors are tested afresh.
constexpr int kCoverFaces = 1024;
struct NearCover {
    // Transpose once on collection. Each draw can test four faces at a time.
    Vec4 faces[kCoverFaces / 4][9];
    Vec3 center;
    int count = 0;
    float life = 0, span = 0;
};
NearCover g_cover[4];
bool g_coverRead;
float g_narrowFor;

void forget_misses() {
    near_pose_forget();
    g_nearProbe = {};
    for (auto& m : g_misses)
        m = NearReaction();
    for (auto& c : g_cover)
        c.life = 0;
    g_coverRead = false;
    g_narrowFor = 0;
}

bool same_opponent(const NearReaction& m, const ObservedPose& h) {
    return h.actor && h.actor == m.actor && h.skel.top == m.top && h.skel.node[0] == m.root;
}

void age_misses(float dt) {
    g_coverRead = false;
    g_narrowFor = max(0.f, g_narrowFor - dt);
    for (auto& c : g_cover)
        c.life = max(0.0f, c.life - dt);
    for (int i = 0; i < kMaxMen; ++i) {
        NearReaction& m = g_misses[i];
        if (!m.actor)
            continue;
        if (!same_opponent(m, g_seen[i]) || g_seen[i].age > .16f) {
            m = NearReaction();
            continue;
        }
        m.elapsed += dt;
        m.quiet += dt;
        m.block = max(0.f, m.block - dt);
        if (m.pending.score && (m.pending.age += dt) > .09f)
            m.pending.score = 0;
        if (!m.pending.score && !m.block && m.quiet >= kGuardEnd)
            m = NearReaction();
    }
}

NearCover* near_cover(Vec3Arg center) {
    NearCover* oldest = g_cover;
    for (auto& c : g_cover) {
        if (c.life > 0) {
            Vec3 delta = (c.center - center).Abs();
            if (delta.GetY() < .80f && max(delta.GetX(), delta.GetZ()) < c.span)
                return c.count ? &c : nullptr;
        }
        if (c.life < oldest->life)
            oldest = &c;
    }
    if (g_coverRead)
        return nullptr;
    g_coverRead = true;
    // Collect neighbours from the same volley in one query. Otherwise the
    // first row of a crowd can exhaust the draw budget on every frame.
    Vec3 lo = center, hi = center;
    if (!g_narrowFor) {
        for (const auto& m : g_misses) {
            if (m.pending.score <= 0)
                continue;
            Vec3 pos = m.pending.target;
            if (std::abs((pos - center).GetY()) > .65f)
                continue;
            Vec3 first = Vec3::sMin(lo, pos), last = Vec3::sMax(hi, pos);
            if ((last - first).ReduceMax() <= 7.6f) {
                lo = first;
                hi = last;
            }
        }
    }
    Vec3 mid = (lo + hi) * .5f;
    float xyz[] = {mid.GetX(), center.GetY(), mid.GetZ()};
    float span = max(1.0f, .5f * (hi - lo).ReduceMax() + .35f);
    static float raw[kCoverFaces * 9];
    int n = game_cover_triangles(xyz, span + 1.15f, raw, kCoverFaces);
    oldest->center = Vec3(xyz[0], xyz[1], xyz[2]);
    oldest->span = span;
    if (n <= 0 || n >= kCoverFaces) {
        if (n >= kCoverFaces && span > 1.f) {
            g_narrowFor = .32f;
            oldest->life = 0;
            return nullptr;
        }
        oldest->count = 0;
        oldest->life = .065f;
        return nullptr;
    }
    oldest->count = (n + 3) / 4;
    // Repeat the last face to fill unused lanes without reading past the buffer.
    for (int i = n; i < oldest->count * 4; ++i)
        memcpy(raw + i * 9, raw + (n - 1) * 9, 9 * sizeof(float));
    for (int i = 0; i < oldest->count; ++i) {
        const float* t = raw + 36 * i;
        for (int j = 0; j < 9; ++j)
            oldest->faces[i][j] = Vec4(t[j], t[j+9], t[j+18], t[j+27]);
    }
    oldest->life = .32f;
    return oldest;
}

Vec3 near_point(const float* p) { return Vec3(p[0], p[1], p[2]); }

// Return the first surface distance, in metres. Use the door pose even
// before the first active body has created a physics world.
float near_surface(const NearCover& c, Vec3Arg start, Vec3Arg unit) {
    Vec4 distances = Vec4::sReplicate(FLT_MAX);
    for (int i = 0; i < c.count; ++i) {
        const Vec4* t = c.faces[i];
        distances = Vec4::sMin(distances, RayTriangle4(start, unit, t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8]));
    }
    float best = distances.ReduceMin();
    for (int i = 0; i < g_doorCount; ++i) {
        const Door& door = g_doors[i];
        if ((door.target.GetTranslation() - start).LengthSq() > Square(door.half.Length() + 2.5f))
            continue;
        Mat44 local = door.target.InversedRotationTranslation();
        float t = RayAABox(local * start, RayInvDirection(local.Multiply3x3(unit)), -door.half, door.half);
        if (door.platform && door.platform->count && t < best)
            t = platform_ray(door, local * start, local.Multiply3x3(unit * 3)) * 3;
        best = min(best, max(0.f, t));
    }
    return best;
}

float near_weight(const NearReaction& m) {
    if (!m.power)
        return 0;
    float rise = smooth(m.elapsed / (m.boss ? .046f : .055f));
    if (m.boss)
        return .66f * m.power * rise * (1.f - smooth((m.elapsed - .055f) / .102f));
    // The initial flinch settles into a shallower guard. A burst extends
    // that guard without restarting the attack of the motion.
    float settle = 1.f - .34f * smooth((m.elapsed - .145f) / .11f);
    return m.power * rise * settle * (1.f - smooth((m.quiet - .20f) / (kGuardEnd - .20f)));
}

void confirm_miss(NearReaction& m, const ObservedPose& h) {
    NearPass& pass = m.pending;
    if (!pass.score)
        return;
    Vec3 head = h.current[kHead].GetTranslation();
    NearCover* c = near_cover(head);
    if (!c)
        return; // A later draw may have geometry. Never guess through a wall.
    pass.score = 0;
    Vec3 delta = pass.to - pass.from;
    float length = delta.Length();
    Vec3 unit = delta / length;
    // Test only the travelled segment near this opponent. The end of an
    // ordinary frame is not an impact. Require a surface at the endpoint.
    float begin = Clamp((head - pass.from).Dot(unit) - 1.05f, 0.f, length);
    float hit = begin + near_surface(*c, pass.from + unit * begin, unit);
    float power = pass.pass;
    Vec3 point = pass.point, target = pass.target;
    bool impact = std::abs(hit - length) <= .045f && (pass.to - head).LengthSq() < Square(kImpactRadius);
    if (impact) {
        float surface = 1.f - (pass.to - head).Length() / kImpactRadius;
        if (surface > power || (point - pass.from).Dot(unit) > hit) {
            power = surface;
            point = pass.from + unit * max(0.f, hit - .012f);
            target = head;
        }
    }
    if (power <= 0 || (point - pass.from).Dot(unit) > hit + .002f)
        return;
    Vec3 toward = point - target;
    float gap = toward.Length();
    if (gap > .001f && near_surface(*c, target, toward / gap) < gap - .002f)
        return;
    Vec3 across = horizontal(h.current[kUpArmR].GetTranslation() - h.current[kUpArmL].GetTranslation())
        .NormalizedOr(Vec3::sAxisX());
    float lateral = (point - head).Dot(across);
    float side = Clamp(lateral / .15f, -1.f, 1.f);
    power = .30f + .70f * smooth(power);
    if (m.quiet >= kMissGap) {
        m.elapsed = 0;
        m.sampled = false;
        m.side = side;
        m.power = power;
        m.boss = game_boss(h.actor) != 0;
        if (config_log())
            game_log("near %p %s side %.2f power %.2f boss %d end to surface %.3f m", h.actor,
                impact ? "impact" : "pass", side, power, m.boss, hit == FLT_MAX ? -1.f : hit - length);
    } else if (!m.boss) {
        m.side += (side - m.side) * .24f;
        m.power = max(power, .87f * m.power);
    }
    m.quiet = 0;
}
} // namespace

extern "C" void ragdoll_near_flight(const float from[3], const float to[3], unsigned owner) {
    if (!config_near_miss_reactions() || !from || !to)
        return;
    Vec3 a = near_point(from), b = near_point(to), delta = b - a;
    float length = delta.Length();
    if (!(length > .001f && length < 100.f))
        return;
    Vec3 unit = delta / length;
    for (int i = 0; i < kMaxMen; ++i) {
        const ObservedPose& h = g_seen[i];
        if (!h.actor || !h.count || h.age > .12f || h.skel.part[kHead] < 0 ||
            h.skel.part[kUpArmR] < 0 || h.skel.part[kUpArmL] < 0)
            continue;
        Vec3 head = h.current[kHead].GetTranslation();
        float along = (head - a).Dot(unit);
        if ((a + unit * Clamp(along, 0.f, length) - head).LengthSq() > Square(.86f))
            continue;
        if (game_shot_owner(h.actor, owner) || find(h.actor) >= 0)
            continue;
        NearReaction& m = g_misses[i];
        if (!same_opponent(m, h)) {
            m = NearReaction();
            m.actor = h.actor;
            m.top = h.skel.top;
            m.root = h.skel.node[0];
        }
        if (m.block > 0)
            continue;
        NearPass p;
        p.from = a;
        p.to = b;
        p.target = head;
        p.point = b;
        for (int part : {kHead, kUpArmR, kUpArmL}) {
            Vec3 center = h.current[part].GetTranslation();
            float t = (center - a).Dot(unit);
            // Count a pass when the round actually crosses the closest
            // point. Bullet Time can split one round into many segments.
            if (!(t > 0 && t <= length))
                continue;
            Vec3 q = a + unit * t;
            float radius = part == kHead ? .50f : .35f;
            float score = 1.f - (q - center).Length() / radius;
            if (score > p.pass) {
                p.pass = score;
                p.point = q;
                p.target = center;
            }
        }
        // A speculative impact must not displace another pellet's real pass.
        p.score = p.pass > 0 ? 1.f + p.pass : 1.f - (b - head).Length() / kImpactRadius;
        if (p.score > m.pending.score)
            m.pending = p;
    }
}

extern "C" void ragdoll_near_hit(void* actor) {
    for (int i = 0; i < kMaxMen; ++i) {
        const ObservedPose& h = g_seen[i];
        if (actor && actor == h.actor) {
            NearReaction& m = g_misses[i];
            m = NearReaction();
            m.actor = actor;
            m.top = h.skel.top;
            m.root = h.skel.node[0];
            m.block = .10f;
        }
    }
}

extern "C" void ragdoll_near_draw(void* top) {
    for (int i = 0; i < kMaxMen; ++i) {
        NearReaction& m = g_misses[i];
        const ObservedPose& h = g_seen[i];
        if (m.top != top || !same_opponent(m, h) || !h.count || h.age > .12f)
            continue;
        if (find(h.actor) >= 0 || !game_skeleton_matches(h.actor, &h.skel) || game_is_dead(h.actor)) {
            m = NearReaction();
            return;
        }
        confirm_miss(m, h);
        float weight = near_weight(m);
        if (weight > .001f) {
            float shift = near_pose_draw(h.skel, weight, m.side);
            if (!m.sampled && !g_nearProbe.top && m.elapsed >= .055f && config_log()) {
                m.sampled = true;
                g_nearProbe = {top, h.skel.node[h.skel.part[kHead]], h.current[kHead].GetTranslation(), shift};
            }
        }
        return;
    }
}

extern "C" void ragdoll_near_restore(const void* top) {
    if (g_nearProbe.top && (!top || top == g_nearProbe.top)) {
        float cached[12];
        float shift = game_cached_world(g_nearProbe.head, cached)
            ? (near_point(cached + 9) - g_nearProbe.before).Length() : -1.f;
        game_log("near pose %p requested %.3f m cached %.3f m", g_nearProbe.top, g_nearProbe.requested, shift);
        g_nearProbe = {};
    }
    near_pose_restore(top);
}

// A settings change keeps the observed skeletons used by bullet reactions.
// On a save load those pointers can already be stale, so reset only forgets.
extern "C" void ragdoll_near_stop(void) {
    near_pose_restore(nullptr);
    forget_misses();
}

extern "C" void ragdoll_near_reset(void) {
    forget_misses();
    for (auto& h : g_seen)
        h.actor = nullptr;
}

extern "C" float ragdoll_near_state(void* actor, float* side) {
    for (int i = 0; i < kMaxMen; ++i)
        if (g_misses[i].actor == actor && same_opponent(g_misses[i], g_seen[i])) {
            if (side)
                *side = g_misses[i].side;
            return near_weight(g_misses[i]);
        }
    return 0;
}
