// Active opponents share the falling bodies' world. The pose controller
// chooses effort-limited motor targets. Ground reaction, not a pelvis
// constraint, carries the weight.
namespace {
struct ObservedPose {
    void* actor = nullptr;
    GameSkeleton skel = {};
    Mat44 previous[RAGDOLL_PARTS], current[RAGDOLL_PARTS];
    float age = 0, interval = 0, seen = 0;
    int count = 0;
} g_seen[kMaxMen];

void forget_reactions() {
    for (auto& h : g_seen)
        h.actor = nullptr;
}

void age_observations(float dt) {
    for (auto& h : g_seen) {
        if (!h.actor)
            continue;
        h.age += dt;
        if ((h.seen += dt) > 0.30f)
            h.actor = nullptr;
    }
}

void observe_draw(void* top, const float placement[12]) {
    for (auto& h : g_seen) {
        if (!h.actor || h.skel.top != top)
            continue;
        if (h.count && h.age < 0.004f)
            return; // shadows and accessory passes can revisit this pose
        if (!game_skeleton_matches(h.actor, &h.skel) || find(h.actor) >= 0) {
            h.actor = nullptr;
            return;
        }
        Mat44 world[RAG_MAX_NODES];
        for (int n = 0; n < h.skel.count; ++n) {
            float m[12];
            game_read_local(h.skel.node[n], m);
            world[n] = (n ? world[h.skel.parent[n]] : load(placement)) * load(m);
        }
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            if (h.skel.part[i] < 0)
                continue;
            if (h.count)
                h.previous[i] = h.current[i];
            h.current[i] = world[h.skel.part[i]];
        }
        h.count = min(h.count + 1, 2);
        h.interval = h.age;
        h.age = 0;
        return;
    }
}

void inherit_motion(Doll& d, Mat44Arg top) {
    for (auto& h : g_seen) {
        if (h.actor != d.character)
            continue;
        h.actor = nullptr;
        if (h.count < 2 || h.age > 0.12f || !(h.interval >= 0.004f && h.interval < 0.12f) ||
            h.skel.top != d.skel.top || h.skel.node[0] != d.skel.node[0])
            return;
        Mat44 sampled[RAG_MAX_NODES], current[RAG_MAX_NODES];
        frozen_world(d, top, current);
        if ((current[d.skel.part[kPelvis]].GetTranslation() - h.current[kPelvis].GetTranslation()).Length() > 0.4f ||
            (h.current[kPelvis].GetTranslation() - h.previous[kPelvis].GetTranslation()).Length() > kWalkMost * h.interval)
            return;
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            if (d.skel.part[i] < 0 || h.skel.part[i] < 0)
                return;
            d.sample[i] = h.previous[i];
            sampled[d.skel.part[i]] = h.current[i];
        }
        sample_motion(d, sampled, h.interval, kFlySpeed);
        // The animation advances the entire model, including its planted
        // foot. Feeding that translation unfiltered into the stance solver
        // makes even a glancing hit on a runner act like a flying tackle.
        // Carry the direction and a fraction of one catch step. Preserve
        // independent swing and the speed of a real drop.
        Vec3 original = d.flying[kPelvis];
        Vec3 travel = original;
        travel.SetY(0);
        float speed = travel.Length();
        float fraction = 0.62f / Sqrt(0.62f * 0.62f + speed * speed);
        Vec3 carry = travel * fraction;
        // The upward bob of a running pelvis is not a jump. Otherwise the
        // stance leg inherits enough lift to miss a full support cycle.
        float rise = original.GetY() * (original.GetY() > 0 ? fraction : 1.0f);
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            Vec3 swing = d.flying[i] - original;
            if (swing.Length() > 2.0f)
                swing *= 2.0f / swing.Length();
            d.flying[i] = carry + swing + Vec3(0, rise, 0);
        }
        d.sampled = true;
        return;
    }
}
} // namespace

// Called by the solver with bodies locked. Collect this tick's manifold
// only. A side contact, a speculative contact across a gap, and the catch
// plane below the level must never masquerade as a supporting foot.
void support_contact(const Body& a, const Body& b, const ContactManifold& m) {
    bool first = a.IsStatic();
    const Body& foot = first ? b : a;
    const Body& ground = first ? a : b;
    float up = first ? m.mWorldSpaceNormal.GetY() : -m.mWorldSpaceNormal.GetY();
    ObjectLayer layer = foot.GetObjectLayer();
    if (up < 0.6f || m.mPenetrationDepth < -0.003f || layer < kDollLayers || layer >= kGunLayers || !(layer & 1))
        return;
    Doll& d = g_doll[(layer - kDollLayers) / 2];
    if (d.reaction.active && d.born == foot.GetUserData()) {
        if (ground.GetID() != (d.level.IsInvalid() ? d.floor : d.level))
            return;
        int k = foot.GetID() == d.body[kFootR] ? 0 : foot.GetID() == d.body[kFootL] ? 1 : -1;
        if (k < 0)
            return;
        ReactionFoot& f = d.reaction.foot[k];
        for (uint j = 0; j < m.mRelativeContactPointsOn1.size(); ++j) {
            Vec3 p(first ? m.GetWorldSpaceContactPointOn1(j) : m.GetWorldSpaceContactPointOn2(j));
            if (foot.GetPointVelocity(RVec3(p)).GetY() > 0.45f)
                continue;
            f.contact += p;
            ++f.samples;
        }
    }
}

Vec3 horizontal(Vec3Arg v) { return Vec3(v.GetX(), 0, v.GetZ()); }

Vec3 reaction_at(const Doll& d, int i) {
    return part_position(d, i);
}

void reaction_com(Doll& d) {
    Reaction& r = d.reaction;
    r.center = r.velocity = Vec3::sZero();
    float mass = 0;
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        const Body* b = read_part(d.body[i]);
        if (!b)
            continue;
        r.center += Vec3(b->GetCenterOfMassPosition()) * kMass[i];
        r.velocity += b->GetLinearVelocity() * kMass[i];
        mass += kMass[i];
    }
    r.center /= mass;
    r.velocity /= mass;
}

void balance_start(Doll& d) {
    Reaction& r = d.reaction;
    Vec3 up = Vec3::sAxisY();
    auto at = [&](int i) { return reaction_at(d, i); };
    Vec3 side = at(kUpLegR) - at(kUpLegL);
    r.right = horizontal(side).NormalizedOr(Vec3::sAxisX());
    r.forward = r.right.Cross(up);
    Quat upright = frame_of(r.right, up).GetQuaternion();
    Vec3 hips = (at(kUpLegR) + at(kUpLegL)) * 0.5f;
    Quat hip = upright * frame_of(side, (at(kTorso) - hips).NormalizedOr(up)).GetQuaternion().Conjugated();
    Quat chest = upright * frame_of(at(kUpArmR) - at(kUpArmL),
        (at(kHead) - at(kTorso)).NormalizedOr(up)).GetQuaternion().Conjugated();
    for (int i = 0; i < RAGDOLL_PARTS; ++i)
        r.rest[i] = ((i == kPelvis ? hip : i < kUpLegR ? chest : Quat::sIdentity()) *
            g_world->GetBodyInterface().GetRotation(d.body[i])).Normalized();
    // Local bone axes are fixed for the lifetime of this articulated body.
    for (int i : {kLoArmR, kLoArmL, kLoLegR, kLoLegL}) {
        Joint& j = d.joint[i];
        const auto* c = static_cast<const HingeConstraint*>(d.constraint[i]);
        j.frame1 = basis(j.upper, j.axis).Conjugated();
        j.frame2 = basis(c->GetLocalSpaceNormalAxis2(), c->GetLocalSpaceHingeAxis2()).Conjugated();
    }
    r.height = 0;
    for (int k = 0; k < 2; ++k) {
        int thigh = k ? kUpLegL : kUpLegR;
        ReactionFoot& foot = r.foot[k];
        foot.ankle = at(thigh + 2);
        foot.upper = (at(thigh) - at(thigh + 1)).Length();
        foot.lower = (at(thigh + 1) - foot.ankle).Length();
        foot.height = kAnkleHeight + (foot.upper + foot.lower) * 0.967f -
                      (r.rest[kPelvis] * d.joint[thigh].anchor).GetY();
        r.height += foot.height * 0.5f;
    }
    // A low starting stance is not a collapse. Measure loss of height
    // from the stance the legs actually supported, including a crouch.
    r.stanceHeight = Clamp(at(kPelvis).GetY() - d.floor_y, r.height * .6f, r.height);
    reaction_com(d);
    r.hipOffset = horizontal(at(kPelvis) - d.rise.feet);
    // The bullet hook can run before the renderer has a scene to query.
    // Let the first draw load the level when the initial scan was empty.
    if (!d.scanned) {
        add_level(d, at(kPelvis));
        if (d.level.IsInvalid())
            d.scanned = false;
    }
}

void stop_muscles(Doll& d) {
    Reaction& r = d.reaction;
    if (!r.active)
        return;
    --g_balancing;
    r.active = false;
    for (int i = 1; i < RAGDOLL_PARTS; ++i) {
        if (!d.constraint[i])
            continue;
        if (d.joint[i].hinge)
            static_cast<HingeConstraint*>(d.constraint[i])->SetMotorState(EMotorState::Off);
        else {
            auto* c = static_cast<SwingTwistConstraint*>(d.constraint[i]);
            c->SetSwingMotorState(EMotorState::Off);
            c->SetTwistMotorState(EMotorState::Off);
        }
    }
}

void resume_fall(Doll& d) {
    Vec3 feet = d.rise.feet;
    d.rise = Rise();
    d.rise.initialFeet = d.rise.feet = feet;
    d.rise.pelvis = reaction_at(d, kPelvis);
    d.age = 0;
    d.next_log = 0.5f;
}

void brace_limb(Doll& d, int part, float angle, float torque) {
    auto* c = static_cast<HingeConstraint*>(d.constraint[part]);
    if (!c)
        return;
    MotorSettings motor(3.8f, 0.90f);
    motor.SetTorqueLimit(torque);
    c->GetMotorSettings() = motor;
    c->SetTargetAngle(DegreesToRadians(angle));
    c->SetMotorState(EMotorState::Position);
}

void drop_balance(Doll& d) {
    stop_muscles(d);
    if (!d.down)
        return;
    resume_fall(d);
    // A survivor flexes at the knees as the support gives way. The regular
    // knockdown path releases these drives after kBraceTime or on death.
    for (int k = 0; k < 2; ++k) {
        bool hurt = d.reaction.foot[k].flinch > 0;
        brace_limb(d, k ? kLoLegL : kLoLegR, hurt ? 74.0f : 45.0f, hurt ? 78.0f : 54.0f);
    }
    game_log("reaction fall %p steps %d", d.character, d.reaction.steps);
}

void end_living_reaction(Doll& d, float follow) {
    Reaction& r = d.reaction;
    d.down = false;
    r.firing = 0;
    // Gameplay death is immediate. A short physical follow-through is
    // possible only on a fresh trunk wound while still upright.
    if (follow > 0 || r.sinceHit > 0.15f || (r.lastPart != kTorso && r.lastPart != kPelvis) ||
        r.strength >= 36.0f || horizontal(r.velocity).Length() > 2.45f ||
        reaction_at(d, kPelvis).GetY() - d.floor_y < 0.60f * r.height) {
        stop_muscles(d);
        return;
    }
    r.fatalTime = r.lastPart == kPelvis ? 0.77f : 0.55f;
    r.fade = r.fatalTime;
}

void muscle(Doll& d, int part, QuatArg orientation, float frequency, float torque) {
    MotorSettings m(frequency, part >= kUpArmR && part <= kHandL ? 1.8f : 1.0f);
    m.SetTorqueLimit(torque);
    if (d.joint[part].hinge) {
        auto* c = static_cast<HingeConstraint*>(d.constraint[part]);
        c->GetMotorSettings() = m;
        c->SetTargetOrientationBS(orientation);
        c->SetMotorState(EMotorState::Position);
    } else {
        auto* c = static_cast<SwingTwistConstraint*>(d.constraint[part]);
        c->GetSwingMotorSettings() = m;
        c->GetTwistMotorSettings() = m;
        c->SetTargetOrientationBS(orientation);
        c->SetSwingMotorState(EMotorState::Position);
        c->SetTwistMotorState(EMotorState::Position);
    }
}

// Limit the length of the step, test the ankle sweep and the supporting
// surface independently. A wall shortens the stride, it never creates lift.
bool step_landing(const Doll& d, Vec3Arg start, Vec3& to) {
    Vec3 up = Vec3::sAxisY();
    float floor = d.floor_y;
    if (!d.level.IsInvalid()) {
        float fraction;
        Vec3 normal;
        Vec3 way = horizontal(to - start);
        if (way.LengthSq() > 0.0001f && meets(d, start + up * 0.055f, way, fraction, normal))
            to = start + way * max(0.0f, fraction - 0.12f / way.Length());
        for (int end : {-1, 0, 1}) {
            Vec3 check = to + d.reaction.forward * (0.09f * end);
            check.SetY(d.floor_y + 0.25f);
            float depth = floor_below(d, check, 0.43f);
            if (!(depth >= 0.12f && depth <= 0.38f))
                return false;
            if (end == 0)
                floor = check.GetY() - depth;
        }
    }
    to.SetY(floor + kAnkleHeight);
    for (const Man& man : g_man) {
        if (man.top && man.top != d.skel.top && man.walk.known &&
            (man.walk.feet - to).LengthSq() < 0.28f * 0.28f)
            return false;
    }
    return true;
}

void choose_step(Doll& d, Vec3Arg capture) {
    Reaction& r = d.reaction;
    if (r.moving >= 0 || !r.contacts || d.age - r.lastStep < 0.045f || r.blend > 0)
        return;
    Vec3 center = Vec3::sZero();
    int count = 0;
    for (int k = 0; k < 2; ++k)
        if (r.contacts & (1 << k)) {
            Vec3 sole = r.foot[k].ankle + r.forward * 0.052f;
            center += sole + (r.foot[k].contact - sole) * 0.2f;
            count++;
        }
    center /= float(count);
    Vec3 error = horizontal(capture - center);
    float ahead = error.Dot(r.forward), across = error.Dot(r.right);
    bool both = r.contacts == 3;
    if (both && std::abs(ahead) < 0.116f && std::abs(across) < 0.148f)
        return;
    int leg = both ? (across > 0 ? 0 : 1) : (r.contacts & 1 ? 1 : 0);
    if (both && std::abs(across) < 0.075f)
        leg = (r.foot[0].ankle - r.foot[1].ankle).Dot(error) > 0 ? 1 : 0;
    ReactionFoot& f = r.foot[leg];
    Vec3 plant = r.foot[1 - leg].ankle;
    float outward = leg ? -1.0f : 1.0f;
    Vec3 goal = capture + horizontal(r.velocity) * 0.12f - r.forward * 0.055f + r.right * (outward * 0.12f);
    float gap = (goal - plant).Dot(r.right) * outward;
    goal += r.right * (outward * (Clamp(gap, 0.17f, 0.40f) - gap));
    Vec3 way = horizontal(goal - f.ankle);
    if (way.Length() > 0.47f)
        way *= 0.47f / way.Length();
    goal = f.ankle + way;
    if (both && way.Length() < 0.085f)
        return;
    if (!step_landing(d, f.ankle, goal))
        return;
    f.from = f.ankle;
    f.to = goal;
    f.lifted = !(r.contacts & (1 << leg));
    r.moving = leg;
    r.stride = 0;
    r.period = Clamp(0.125f + 0.22f * way.Length(), 0.13f, 0.235f);
}

void balance_step(Doll& d) {
    Reaction& r = d.reaction;
    reaction_com(d);
    Vec3 up = Vec3::sAxisY();
    Vec3 hips = reaction_at(d, kPelvis);
    float power = d.down ? 1.0f : smooth(r.fade / r.fatalTime);
    float g = max(1.0f, -g_world->GetGravity().GetY());
    Vec3 capture = r.center + horizontal(r.velocity) * Sqrt(Clamp(r.center.GetY() - d.ground, 0.35f, 1.3f) / g);
    for (int k = 0; k < 2; ++k)
        r.foot[k].ankle = reaction_at(d, k ? kFootL : kFootR);
    choose_step(d, capture);

    Vec3 stand = (r.foot[0].ankle + r.foot[1].ankle) * 0.5f + r.forward * 0.052f;
    Vec3 correction = horizontal(r.center - stand) * 2.8f + horizontal(r.velocity) * 0.85f;
    float pitch = Clamp(correction.Dot(r.forward), -0.25f, 0.25f);
    float roll = Clamp(correction.Dot(r.right), -0.16f, 0.16f);
    Quat balance = Quat::sRotation(r.right, pitch) * Quat::sRotation(r.forward, -roll);
    // Apply each muscle force and its reaction at the same world point.
    // This leaves the net linear and angular impulse zero. Only contact
    // friction can brake the whole body. An airborne leg gives no support.
    if (r.contacts) {
        BodyInterface& bi = g_world->GetBodyInterface();
        Vec3 accel = horizontal(stand - r.center) * 18.0f - horizontal(r.velocity) * 7.5f;
        float cap = r.contacts == 3 ? 3.2f : 2.0f;
        if (accel.Length() > cap)
            accel *= cap / accel.Length();
        float mass = 0;
        for (float m : kMass)
            mass += m;
        Vec3 thrust = accel * (mass * power);
        bi.AddForce(d.body[kPelvis], thrust, RVec3(r.center));
        for (int k = 0; k < 2; ++k)
            if (r.contacts & (1 << k))
                bi.AddForce(d.body[k ? kFootL : kFootR], -thrust * (r.contacts == 3 ? 0.5f : 1.0f), RVec3(r.center));
    }

    Quat goal[RAGDOLL_PARTS];
    float bend = Clamp(-r.kick.Dot(r.forward) * 0.22f, -0.16f, 0.30f);
    float tilt = Clamp(r.kick.Dot(r.right) * 0.14f, -0.18f, 0.18f);
    Quat recoil = Quat::sRotation(r.right, bend) * Quat::sRotation(r.forward, tilt);
    goal[kPelvis] = r.rest[kPelvis];
    for (int i = kTorso; i < kUpLegR; ++i)
        goal[i] = recoil * r.rest[i];

    // On a missed catch step the hips can stay high while the chest
    // pitches forward. Yield with both knees and right the chest before
    // the legs reach full extension, even after the initial flinch.
    float upright = (reaction_at(d, kHead) - hips).NormalizedOr(up).GetY();
    float high = smooth(((hips.GetY() - d.floor_y) / max(.1f, r.height) - .62f) / .15f);
    float yieldKnees = high * smooth((.90f - upright) / .19f);
    for (int k = 0; k < 2; ++k) {
        int root = k ? kUpLegL : kUpLegR;
        ReactionFoot& f = r.foot[k];
        Vec3 ankle = f.ankle;
        bool swing = r.moving == k;
        if (swing) {
            r.stride += kStep;
            float t = min(1.0f, r.stride / r.period);
            ankle = f.from + (f.to - f.from) * smooth(t) + up * (0.125f * Sin(JPH_PI * t));
        } else {
            ankle.SetY(d.floor_y + kAnkleHeight);
        }
        f.flinch = max(0.0f, f.flinch - kStep);
        float soften = smooth(f.flinch / 0.32f);
        Vec3 pivot = hips + goal[kPelvis] * d.joint[root].anchor;
        float heightError = d.floor_y + f.height - hips.GetY() - .17f * yieldKnees;
        pivot.SetY(pivot.GetY() + Clamp(heightError * 0.85f, -0.07f, 0.17f) - 0.025f * soften);
        Vec3 upper, lower;
        const Joint& knee = d.joint[root + 1];
        Vec3 span = ankle - pivot;
        float flex = DegreesToRadians(20.0f + max(23.0f * soften, 45.0f * yieldKnees));
        float reach = Sqrt(f.upper*f.upper + f.lower*f.lower + 2*f.upper*f.lower*Cos(flex));
        if (span.Length() > reach)
            span *= reach / span.Length();
        two_link(f.upper, f.lower, knee.swing, span, r.forward, upper, lower);
        Vec3 axis = upper.Cross(lower).NormalizedOr(r.right);
        goal[root] = (basis(upper, axis) * knee.frame1).Normalized();
        goal[root + 1] = (basis(lower, axis) * knee.frame2).Normalized();
        goal[root + 2] = swing ? f.flat : balance * f.flat;
        if (swing) {
            BodyInterface& bi = g_world->GetBodyInterface();
            Vec3 drive = (ankle - f.ankle) * 2400.0f - bi.GetLinearVelocity(d.body[root + 2]) * 90.0f;
            if (drive.Length() > 385.0f)
                drive *= 385.0f / drive.Length();
            bi.AddForce(d.body[root + 2], drive * power, RVec3(f.ankle));
            bi.AddForce(d.body[kPelvis], -drive * power, RVec3(f.ankle));
        }
        f.contact = Vec3::sZero();
        f.samples = 0;
    }
    bool stable = r.contacts && r.unsupported < 0.03f && horizontal(r.velocity).Length() < 1.10f &&
                  horizontal(capture - hips).Length() < 0.30f && hips.GetY() > d.floor_y + r.height * 0.8f;
    r.firing = arm_targets(r.arms, d, kStep, game_weapon_id(d.character), d.down && stable, goal, r.aim);
    if (!d.down || !stable)
        r.firing = 0;
    Quat pelvis = g_world->GetBodyInterface().GetRotation(d.body[kPelvis]).SLERP(goal[kPelvis], 0.15f);
    for (int i = 1; i < RAGDOLL_PARTS; ++i) {
        bool arm = i >= kUpArmR && i <= kHandL;
        bool leg = i >= kUpLegR;
        bool ankle = i == kFootR || i == kFootL;
        float cap = arm ? 52.0f : ankle ? 105.0f : leg ? 245.0f : i == kTorso ? 210.0f : 38.0f;
        float hz = leg ? 11.0f : arm ? 9.0f : 7.0f;
        if (i == kTorso)
            cap += 100.0f * yieldKnees;
        if (leg) {
            float yield = smooth(r.foot[i >= kUpLegL].flinch / 0.32f);
            hz -= 3.0f * yield;
            cap *= 1.0f - 0.30f * yield;
        }
        Quat parent = kBoneParent[i] == kPelvis ? pelvis : goal[kBoneParent[i]];
        Quat local = parent.Conjugated() * goal[i];
        muscle(d, i, local.Normalized(), hz, cap * power);
    }
}

void balance_result(Doll& d) {
    Reaction& r = d.reaction;
    r.contacts = 0;
    for (int k = 0; k < 2; ++k) {
        ReactionFoot& f = r.foot[k];
        if (f.samples) {
            f.contact /= float(f.samples);
            r.contacts |= 1 << k;
            if (f.supportTime > 0.05f && k != r.moving)
                r.slip = max(r.slip, horizontal(reaction_at(d, k ? kFootL : kFootR) - f.ankle).Length());
            f.supportTime += kStep;
        } else
            f.supportTime = 0;
    }
    if (r.moving >= 0 && !(r.contacts & (1 << r.moving)))
        r.foot[r.moving].lifted = true;
    if (r.moving >= 0 && r.stride > r.period * 0.72f &&
        ((r.contacts & (1 << r.moving)) || r.stride > r.period + 0.09f)) {
        if ((r.contacts & (1 << r.moving)) && r.foot[r.moving].lifted &&
            horizontal(reaction_at(d, r.moving ? kFootL : kFootR) - r.foot[r.moving].from).Length() > 0.055f)
            ++r.steps;
        r.moving = -1;
        r.lastStep = d.age;
    }
    r.sinceHit += kStep;
    Vec3 hips = reaction_at(d, kPelvis);
    float elevation = hips.GetY() - d.floor_y;
    float vertical = (reaction_at(d, kHead) - hips).NormalizedOr(Vec3::sAxisY()).GetY();
    if (config_log() && (d.age >= r.nextTrace || r.firing != r.tracedFire || r.steps != r.tracedSteps)) {
        r.nextTrace = d.age + 0.095f;
        r.tracedFire = r.firing;
        r.tracedSteps = r.steps;
        Vec3 v = g_world->GetBodyInterface().GetLinearVelocity(d.body[kPelvis]);
        auto knee = [&](int part) {
            auto* c = static_cast<HingeConstraint*>(d.constraint[part]);
            return c ? RadiansToDegrees(c->GetCurrentAngle()) : 0.0f;
        };
        game_log("reaction %p t %.3f com %.3f %.3f %.3f hips m/s %.3f %.3f %.3f support %d swing %d steps %d "
            "wound %d hand %d reach %.2f wrist gap %.3f fire %d height %.3f up %.3f knees %.1f %.1f",
            d.character, d.age, r.center.GetX(), r.center.GetY(), r.center.GetZ(),
            v.GetX(), v.GetY(), v.GetZ(), r.contacts, r.moving, r.steps, r.arms.part, r.arms.hand, r.arms.weight,
            r.arms.hand < 0 ? 0.0f : (reaction_at(d, r.arms.hand) - r.arms.wrist).Length(), r.firing,
            elevation, vertical, knee(kLoLegR), knee(kLoLegL));
    }
    r.kick *= 0.94f;
    if (!d.down && (r.fade -= kStep) <= 0) {
        stop_muscles(d);
        return;
    }
    r.unsupported = r.contacts ? 0 : r.unsupported + kStep;
    // Keep the last safe landing for the existing knockdown solver. Its
    // edge protection must not pull a swinging foot back under the body.
    d.last = hips;
    if (!d.level.IsInvalid() && over_floor(d, d.last))
        d.over = d.last;
    if (r.contacts)
        r.stanceHeight = max(r.stanceHeight, min(elevation, r.height));
    if (elevation < r.stanceHeight * 0.63f || vertical < 0.46f || r.unsupported > 0.30f) {
        game_log("reaction balance lost %p t %.3f height %.3f stance %.3f up %.3f unsupported %.3f",
            d.character, d.age, elevation, r.stanceHeight, vertical, r.unsupported);
        drop_balance(d);
        return;
    }
    if (!d.down)
        return;
    bool quiet = r.contacts && r.moving < 0 && vertical > 0.86f && horizontal(r.velocity).Length() < 0.58f;
    r.quiet = quiet ? r.quiet + kStep : 0;
    r.recover = max(0.0f, r.recover - kStep);
    if (r.recover <= 0 && (r.blend > 0 || r.quiet >= 0.05f || r.sinceHit > 1.15f))
        r.blend = min(1.0f, r.blend + kStep / 0.16f);
    if (r.blend >= 1.0f)
        destroy(d);
}

void reaction_pose(Doll& d, Mat44Arg anchor, Mat44* desired, bool write, Mat44* world) {
    float w = smooth(d.reaction.blend);
    if (w > 0) {
        Mat44 original[RAG_MAX_NODES];
        frozen_world(d, anchor, original);
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            Mat44 target = original[d.skel.part[i]];
            Vec3 pos = desired[i].GetTranslation();
            Quat q = rotation_of(desired[i]);
            Quat dest = rotation_of(target);
            target.SetTranslation(Vec3::sZero());
            desired[i] = Mat44::sRotationTranslation(q.SLERP(dest, w).Normalized(),
                pos + (original[d.skel.part[i]].GetTranslation() - pos) * w) *
                Mat44::sRotation(dest.Conjugated()) * target;
        }
    }
    pose(d, anchor, desired, write, world, nullptr, nullptr);
}

void follow_reaction(Doll& d, float seconds) {
    if (!d.drawn || !(seconds > 0))
        return;
    // Use the physical hips for movement even when the AI tried to advance
    // during the same tick. The game still owns room changes and scripts.
    float where[3], radius;
    if (!game_knock_target(d.character, where, &radius))
        return;
    Vec3 feet(where[0], d.floor_y, where[2]);
    Vec3 drift = horizontal(feet - d.rise.feet);
    if (drift.LengthSq() > 0.80f * 0.80f) {
        destroy(d);
        return;
    }
    Vec3 goal = shown_matrix(d, kPelvis).GetTranslation() - d.reaction.hipOffset;
    Vec3 delta = horizontal(goal - feet);
    d.rise.feet = feet;
    if (delta.LengthSq() < 0.000025f)
        return;
    if (!d.level.IsInvalid()) {
        float fraction;
        Vec3 normal;
        Vec3 from = feet + Vec3(0, 0.90f, 0);
        Vec3 ahead = delta.Normalized() * 0.28f;
        if (meets(d, from, delta + ahead, fraction, normal))
            delta *= Clamp((fraction * (delta + ahead).Length() - 0.28f) / delta.Length(), 0.0f, 1.0f);
        Vec3 at = feet + delta;
        for (float distance : {0.0f, 0.15f}) {
            Vec3 check = at + ahead * (distance / 0.28f);
            float floor = floor_below(d, check + Vec3(0, 0.24f, 0), 0.42f);
            if (floor < 0.12f || floor > 0.36f)
                return;
        }
    }
    Vec3 to = feet + delta;
    float a[] = { feet.GetX(), feet.GetY(), feet.GetZ() };
    float b[] = { to.GetX(), to.GetY(), to.GetZ() };
    if (game_knock_shift(d.character, a, b))
        d.rise.feet = to;
}
