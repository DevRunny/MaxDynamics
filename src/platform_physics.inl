// One local mesh per lift, shared by every passenger. Keep the thresholds,
// walls and holes authored in the level, even when the camera looks away.
RefConst<Shape> platform_shape(const PlatformMesh& source) {
    TriangleList faces;
    faces.reserve(source.count);
    for (int i = 0; i < source.count; ++i) {
        const float* t = source.triangle[i];
        faces.emplace_back(Float3(t[0], t[1], t[2]), Float3(t[3], t[4], t[5]), Float3(t[6], t[7], t[8]));
    }
    MeshShapeSettings mesh;
    mesh.SetEmbedded();
    level::index_mesh(faces, mesh.mTriangleVertices, mesh.mIndexedTriangles);
    mesh.Sanitize();
    auto shape = mesh.Create();
    if (shape.HasError()) {
        game_log("platform mesh: %s", shape.GetError().c_str());
        return nullptr;
    }
    return shape.Get();
}

// Only upward faces can carry a passenger. Shortlist by the actual world
// bounds first, so distant lifts cost no ray casts or level scans.
float platform_below(Vec3Arg at, float depth, int* slot) {
    float below = -1;
    for (int i = 0; i < g_platformCount; ++i) {
        int index = g_platformSlots[i];
        const Door& door = g_doors[index];
        const Body* body = door.body.IsInvalid() ? nullptr : read_part(door.body);
        if (!body)
            continue;
        const AABox& box = body->GetWorldSpaceBounds();
        if (at.GetX() < box.mMin.GetX() || at.GetX() > box.mMax.GetX() ||
            at.GetZ() < box.mMin.GetZ() || at.GetZ() > box.mMax.GetZ() ||
            at.GetY() < box.mMin.GetY() || at.GetY() - depth > box.mMax.GetY())
            continue;
        Vec3 normal;
        float fraction;
        if (!first_surface(body->GetTransformedShape(), at, Vec3(0, -depth, 0), fraction, normal) ||
            normal.GetY() < .55f)
            continue;
        depth *= fraction;
        below = depth;
        if (slot)
            *slot = index;
    }
    return below;
}

// A lift is a contact, not a seat. Passengers can step out, be thrown
// off or drop when a script disables the platform under their feet.
void ride_platform(Doll& d) {
    Vec3 hips = part_position(d, kPelvis);
    int index = -1;
    float below = platform_below(hips, 1.48f, &index);
    if (index >= 0 && !d.level.IsInvalid()) {
        float fixed = static_floor_below(d, hips, below);
        if (fixed >= 0 && fixed + .035f < below)
            index = -1;
    }
    BodyInterface& bi = g_world->GetBodyInterface();
    if (index < 0) {
        if (!d.rider.floor.IsInvalid()) {
            d.rider = Rider();
            d.rider.moved = true;
            d.scanned = false;
            // There may never have been a draw on this lift. Its temporary
            // slab is already below the shaft, so acquire the landing now.
            if (!d.down && d.level.IsInvalid()) {
                add_level(d, hips);
                if (d.level.IsInvalid())
                    bi.SetPosition(d.floor, Vec3(hips.GetX(), d.floor_y - 0.25f, hips.GetZ()),
                                   EActivation::DontActivate);
            }
            d.ragdoll->Activate();
        }
        return;
    }
    const Door& deck = g_doors[index];
    bool boarding = d.rider.floor != deck.body;
    Vec3 travel = deck.step;
    Vec3 speed = travel / kStep;
    if (boarding) {
        d.rider.floor = deck.body;
        d.rider.moved = true;
        // A new physical skeleton can replace a stationary pose relative
        // to the lift. Already falling bodies keep their incoming momentum.
        if (d.age == 0 && !d.sampled && !speed.IsNearZero())
            for (BodyID id : d.body)
                if (!id.IsInvalid())
                    bi.AddLinearVelocity(id, speed);
    }
    if (!travel.IsNearZero() && !d.ragdoll->IsActive())
        d.ragdoll->Activate();
    d.rider.velocity = speed;
    d.ground = d.floor_y = hips.GetY() - below + travel.GetY();
    // The usual temporary slab at the spawn position would block a
    // descending elevator, especially before the first visible frame.
    if (!d.floor.IsInvalid() && bi.GetPosition(d.floor).GetY() > d.floor_y - 2)
        bi.SetPosition(d.floor, Vec3(hips.GetX(), d.floor_y - drop_depth(d) - .75f, hips.GetZ()),
                       EActivation::DontActivate);
    if (d.down) {
        d.rise.feet += travel;
        if (!d.reaction.active) {
            d.rise.initialFeet += travel;
            d.rise.pelvis += travel;
        }
    }
    if (d.reaction.active && d.reaction.moving >= 0) {
        ReactionFoot& foot = d.reaction.foot[d.reaction.moving];
        foot.from += travel;
        foot.to += travel;
    }
}

// A lift's bounds surround its occupants. For short weapon and cover
// queries, intersect its actual mesh in local space, including before
// the first solver update when there is no Jolt body yet.
float platform_ray(const Door& door, Vec3Arg start, Vec3Arg direction) {
    const Body* body = door.body.IsInvalid() ? nullptr : read_part(door.body);
    if (body) {
        RayCastResult hit;
        if (body->GetShape()->CastRay(RayCast(start - body->GetShape()->GetCenterOfMass(), direction),
                                      SubShapeIDCreator(), hit))
            return hit.mFraction;
        return FLT_MAX;
    }
    float best = FLT_MAX;
    for (int i = 0; i < door.platform->count; ++i) {
        const float* t = door.platform->triangle[i];
        best = min(best, RayTriangle(start, direction, Vec3(t[0], t[1], t[2]),
                                    Vec3(t[3], t[4], t[5]), Vec3(t[6], t[7], t[8])));
    }
    return best;
}
