namespace {
// A door can close after takeoff, including within the pickup radius.
// Check both the simulated panel and the placement requested this frame.
bool gunDoorBlocked(Vec3Arg from, Vec3Arg way, Vec3Arg padding) {
    Vec3 mid = from + way * .5f, span = way.Abs() * .5f;
    for (int i = 0; i < g_doorCount; ++i) {
        const Door& door = g_doors[i];
        auto blocked = [&](const Mat44& panel) {
            Vec3 gap = (mid - panel.GetTranslation()).Abs() - span;
            if (gap.GetY() > door.half.GetY() + padding.GetY() ||
                max(gap.GetX(), gap.GetZ()) > door.half.GetX() + door.half.GetZ() + padding.GetX())
                return false;
            Mat44 inv = panel.InversedRotationTranslation();
            if (door.platform && door.platform->count)
                return platform_ray(door, inv * from, inv.Multiply3x3(way)) <= 1;
            return gunIntersection(inv * from, inv.Multiply3x3(way), door.half + padding) >= 0;
        };
        if (blocked(door.current) || blocked(door.target))
            return true;
    }
    return false;
}
} // namespace

extern "C" int weapon_melee_clear(const float chest[3], const float target[3]) {
    Vec3 at = gunVec(chest);
    return !gunDoorBlocked(at, gunVec(target) - at, Vec3(.06f, .10f, .06f));
}

// The controller stays upright and can regain control anywhere along a roll.
// Use its standing capsule, including the space to get up at the far end.
extern "C" int weapon_roll_clear(int slot, const void* top, const float from[3], const float to[3],
    const float player[3], int full) {
    if (!g_world || unsigned(slot) >= WEAPON_SLOTS || guns[slot].level.IsInvalid())
        return 0;
    Vec3 start = gunVec(from), way = gunVec(to) - start;
    float length = way.Length();
    if (!(length > .0001f && length <= (full ? 3.6f : .25f) && std::abs(way.GetY()) < .01f))
        return 0;
    Vec3 dir = way / length, up(0, .94f, 0), center = start + up;
    auto overlaps = [&](Vec3Arg at, float radius) {
        Vec3 p = at - center;
        if (std::abs(p.GetY()) > 1.05f)
            return false;
        p.SetY(0);
        return (p - dir * min(length, max(0.f, p.Dot(dir)))).LengthSq() < Square(radius);
    };
    if (overlaps(gunVec(player) + up, .80f))
        return 0;
    for (const Man& man : g_man)
        if (man.top && man.top != top && overlaps(man.walk.feet + up, .64f))
            return 0;
    // Standing collision bodies are only tracked when there are ragdolls.
    for (const auto& h : g_seen)
        if (h.actor && h.skel.top != top && h.count && h.age < .16f && h.skel.part[kPelvis] >= 0 &&
            overlaps(h.current[kPelvis].GetTranslation(), .64f))
            return 0;
    for (const Doll& d : g_doll) {
        if (!d.live || !d.built || d.skel.top == top || !overlaps(d.last, 1.6f))
            continue;
        if (overlaps(d.last, .53f))
            return 0;
        for (int i : {kTorso, kHead, kLoLegL, kLoLegR})
            if (!d.body[i].IsInvalid() && overlaps(part_position(d, i), .32f + kRadius[i]))
                return 0;
    }

    if (gunDoorBlocked(center, way, Vec3(.32f, .86f, .32f)))
        return 0;

    const TransformedShape level = level_for_cast(guns[slot].level);
    if (!level.mShape)
        return 0;
    CapsuleShape capsule(.54f, .32f);
    capsule.SetEmbedded();
    RShapeCast sweep(&capsule, Vec3::sReplicate(1), RMat44::sTranslation(center), way);
    ShapeCastSettings settings;
    settings.SetBackFaceMode(EBackFaceMode::CollideWithBackFaces);
    AnyHitCollisionCollector<CastShapeCollector> hit;
    level.CastShape(sweep, settings, center, hit);
    if (hit.HadHit())
        return 0;

    // A ray hitting the underside of a floor or a step below a ledge
    // cannot support the roll. Check both shoulders as well as the centre.
    auto supported = [&](Vec3Arg at) {
        Vec3 normal;
        float fraction;
        return first_surface(level, at + Vec3(0, .15f, 0), Vec3(0, -.25f, 0), fraction, normal) &&
            normal.GetY() > .80f && std::abs(.15f - .25f * fraction) <= .08f;
    };
    Vec3 side = dir.Cross(Vec3::sAxisY()) * .24f;
    int steps = full ? 1 + int(length / .22f) : 1;
    for (int i = full ? 0 : 1; i <= steps; ++i) {
        Vec3 at = start + way * (float(i) / steps);
        if (!supported(at) || !supported(at - side) || !supported(at + side))
            return 0;
    }
    return supported(start + way + dir * .24f);
}
