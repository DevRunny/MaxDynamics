// Both container handlers translate along a rail. Only an occupied cab
// needs a physics body. Its panels form one shape in the driver's own
// collision layer, built once and moved between solver updates.
bool attach_cab(Doll& d, const float* placement) {
    CabSample sample;
    int status = game_cab(d.character, &sample);
    if (!status)
        return true;
    if (status < 0 || !placement || !sample.key || sample.count < 1 || sample.count > MAX_CAB_PANELS) {
        game_log("cab %p missing driver or platform pose", d.character);
        return false;
    }
    Mat44 frame = load(sample.world);
    Vec3 at = frame.GetTranslation();
    Vec3 gap = load(placement).GetTranslation() - at;
    // Physics can start one render frame behind a fast cab. A placement
    // in the yard, or a stale object after loading, is never a new seat.
    if (!(gap.LengthSq() < Square(.85f)) || !(std::abs(gap.GetY()) < .25f)) {
        game_log("cab %p rejected pose offset %.2f %.2f %.2f", d.character,
            gap.GetX(), gap.GetY(), gap.GetZ());
        return false;
    }
    StaticCompoundShapeSettings shell;
    shell.SetEmbedded();
    for (int i = 0; i < sample.count; ++i) {
        const CabPanel& p = sample.panel[i];
        Vec3 half(p.half[0], p.half[1], p.half[2]);
        if (!(half.ReduceMin() > .005f && half.ReduceMax() < 3.0f))
            return false;
        shell.AddShape(Vec3(p.center[0], p.center[1], p.center[2]),
            Quat::sRotation(Vec3::sAxisX(), p.pitch), new BoxShape(half, .005f));
    }
    auto shape = shell.Create();
    if (shape.HasError())
        return false;
    d.cab.turn = rotation_of(frame);
    BodyCreationSettings settings(shape.Get(), at, d.cab.turn, EMotionType::Kinematic, d.layer);
    settings.mFriction = .94f;
    settings.mRestitution = .0f;
    settings.mUserData = d.born;
    d.level = g_world->GetBodyInterface().CreateAndAddBody(settings, EActivation::DontActivate);
    if (d.level.IsInvalid())
        return false;
    d.cab.key = sample.key;
    d.cab.current = d.cab.target = at;
    d.ground = d.floor_y = at.GetY();
    d.scanned = true;
    game_log("cab %p attached to %p panels %d floor %.3f", d.character, sample.key, sample.count, d.floor_y);
    return true;
}

bool restrain_driver(Doll& d) {
    // The script keeps the driver aboard, including during the crash.
    // Limit only the reach of the hips through the open side. The floor,
    // frame and dashboard still carry the driver's weight and impacts.
    BodyInterface& bi = g_world->GetBodyInterface();
    DistanceConstraintSettings belt;
    belt.mPoint1 = d.cab.current + Vec3(0, .59f, 0);
    belt.mPoint2 = bi.GetCenterOfMassPosition(d.body[kPelvis]);
    belt.mMinDistance = 0;
    belt.mMaxDistance = .57f;
    d.cab.restraint = bi.CreateConstraint(&belt, d.level, d.body[kPelvis]);
    if (!d.cab.restraint)
        return false;
    g_world->AddConstraint(d.cab.restraint);
    return true;
}

bool sample_cab(Doll& d, float seconds) {
    CabSample sample;
    Cab& c = d.cab;
    if (game_cab(d.character, &sample) != 1 || sample.key != c.key)
        return false;
    Mat44 frame = load(sample.world);
    Vec3 at = frame.GetTranslation();
    Vec3 delta = at - c.target;
    // A changed rail or a jump after a load must not sweep the old cab
    // across the level. The faster campaign truck peaks below 9 m/s.
    if (!(delta.LengthSq() <= Square(.4f + min(.25f, seconds) * 11.0f)) ||
        !(std::abs(delta.GetY()) < .05f) || !(std::abs(c.turn.Dot(rotation_of(frame))) > .9999f))
        return false;
    c.target = at;
    c.velocity = delta / max(seconds, .0001f);
    if (c.velocity.LengthSq() > 100.0f)
        c.velocity = c.velocity.Normalized() * 10.0f;
    return true;
}

void step_cab(Doll& d, int stepsLeft) {
    Cab& c = d.cab;
    BodyInterface& bi = g_world->GetBodyInterface();
    // Match the interpolation clock used by shown_matrix. Do not feed
    // 144 Hz movement as alternating stops and jumps into the 60 Hz solver.
    float ahead = max(0.0f, g_ahead + stepsLeft * kStep);
    Vec3 travel = (c.target + c.velocity * ahead - c.current) / float(stepsLeft);
    if (travel.LengthSq() > Square(.19f))
        travel = travel.Normalized() * .19f;
    if (c.starting) {
        // A newly hit driver already has the carrier's velocity. Preserve
        // the additional impulses applied to individual limbs.
        if (!c.velocity.IsNearZero())
            for (BodyID id : d.body)
                if (!id.IsInvalid())
                    bi.AddLinearVelocity(id, c.velocity);
        c.starting = false;
    }
    if (travel.LengthSq() > 1.e-10f) {
        c.current += travel;
        bi.MoveKinematic(d.level, c.current, c.turn, kStep);
        if (d.down)
            d.rise.feet = c.current;
        if (d.reaction.active && d.reaction.moving >= 0) {
            ReactionFoot& foot = d.reaction.foot[d.reaction.moving];
            foot.from += travel;
            foot.to += travel;
        }
        if (d.support.hand >= 0)
            d.support.point += travel;
    } else if (bi.IsActive(d.level)) {
        bi.DeactivateBody(d.level);
    }
}
