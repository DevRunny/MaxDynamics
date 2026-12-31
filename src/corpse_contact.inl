// A death animation can start with a limb already behind a one-sided face.
// CCD can stop a crossing, but it cannot see a crossing that already happened.
// Give only the trapped limb a short velocity towards the body side of the face.
void free_trapped_limbs(Doll& d) {
    if (!d.clear_steps || d.down || d.reaction.active || d.cab.key || d.level.IsInvalid())
        return;
    bool trapped = false;
    const TransformedShape level = level_for_cast(d.level);
    const Vec3 hips = read_part(d.body[kPelvis])->GetCenterOfMassPosition();
    for (int i : {kHead, kUpArmR, kLoArmR, kHandR, kUpArmL, kLoArmL, kHandL,
                  kLoLegR, kFootR, kLoLegL, kFootL}) {
        if (d.body[i].IsInvalid())
            continue;
        const Body* part = read_part(d.body[i]);
        Vec3 way = part->GetCenterOfMassPosition() - hips;
        float fraction;
        Vec3 normal;
        if (!first_surface(level, hips, way, fraction, normal))
            continue;
        float depth = -normal.Dot(way) * (1 - fraction);
        if (depth <= 0 || depth > 0.20f)
            continue;
        trapped = true;
        Vec3 v = part->GetLinearVelocity();
        float speed = min(0.5f + depth * 18, 2.4f);
        float change = min(speed - v.Dot(normal), 2.4f);
        if (change > 0)
            g_world->GetBodyInterface().SetLinearVelocity(d.body[i], v + normal * change);
    }
    d.clear_steps = trapped ? d.clear_steps - 1 : 0;
}

// Jolt permits a small overlap to keep moving contacts stable. At rest remove
// that allowance against the actual supporting surfaces. A single translation
// preserves all joint distances. Opposing faces limit it in narrow spaces.
struct RestContacts final : CollideShapeCollector {
    struct Plane { Vec3 normal; float depth; };
    Plane planes[16];
    int count = 0;
    bool full = false;

    void AddHit(const CollideShapeResult& hit) override {
        Vec3 n = -hit.mPenetrationAxis.NormalizedOr(Vec3::sZero());
        for (int i = 0; i < count; ++i) {
            if (n.Dot(planes[i].normal) > 0.995f) {
                planes[i].depth = max(planes[i].depth, hit.mPenetrationDepth);
                return;
            }
        }
        if (count < 16)
            planes[count++] = {n, hit.mPenetrationDepth};
        else
            full = true;
    }

    Vec3 allowed(Vec3Arg move) const {
        float scale = 1;
        for (int i = 0; i < count; ++i) {
            float into = -move.Dot(planes[i].normal);
            if (into > 0.0001f)
                scale = min(scale, max(0.0f, 0.002f - planes[i].depth) / into);
        }
        return move * min(scale, 0.028f / max(0.028f, move.Length()));
    }

    Vec3 correction() const {
        Vec3 move = Vec3::sZero();
        if (full)
            return move;
        float rise = 0;
        for (int i = 0; i < count; ++i) {
            const Plane& p = planes[i];
            if (p.depth <= 0.003f)
                continue;
            float distance = min(0.020f, p.depth - 0.002f);
            move += p.normal * max(0.0f, distance - move.Dot(p.normal));
            if (p.normal.GetY() > .995f)
                rise = max(rise, distance);
        }
        Vec3 result = allowed(move);
        // Opposite faces of a jamb can forbid all sideways motion while
        // still leaving room above. Check the ceiling on the vertical path.
        if (rise > result.GetY() && rise > 0) {
            Vec3 up = allowed(Vec3(0, rise, 0));
            if (up.GetY() > result.GetY())
                return up;
        }
        return result;
    }
};

Vec3 rest_correction(const Doll& d) {
    const TransformedShape level = level_for_cast(d.level.IsInvalid() ? d.floor : d.level);
    if (!level.mShape)
        return Vec3::sZero();
    CollideShapeSettings settings;
    settings.mMaxSeparationDistance = 0.03f;
    RestContacts contacts;
    for (BodyID id : d.body)
        if (!id.IsInvalid()) {
            const Body* part = read_part(id);
            level.CollideShape(part->GetShape(), Vec3::sReplicate(1), part->GetCenterOfMassTransform(),
                settings, RVec3::sZero(), contacts);
        }
    return contacts.correction();
}

void shift_corpse(Doll& d, Vec3Arg delta) {
    BodyInterface& bi = g_world->GetBodyInterface();
    for (BodyID id : d.body)
        if (!id.IsInvalid())
            bi.SetPosition(id, bi.GetPosition(id) + delta, EActivation::DontActivate);
    d.last += delta;
}

void settle_corpse(Doll& d) {
    // Sample once per transition to sleep and ease the correction in over
    // 0.1 seconds. A new hit cancels it at the very next physics step.
    constexpr int steps = 6;
    if (d.down || d.rest_steps >= steps || !d.rider.floor.IsInvalid())
        return;
    if (d.rest_steps == 0)
        d.rest_step = rest_correction(d) / float(steps);
    if (d.rest_step.LengthSq() < 1.e-8f) {
        d.rest_steps = steps;
        return;
    }
    ++d.rest_steps;
    shift_corpse(d, d.rest_step);
}
