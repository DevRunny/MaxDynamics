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

// sample_motion needs more than 0.1 ms to measure a velocity.
constexpr float kMinPoseInterval = 0.0001f;

// A successful catch returns control to the game long before a wounded
// limb has recovered. Bosses use the same short history to get a turn
// to fight back, even under sustained fire.
// The addresses below are identity checks only. Never dereference them.
struct RecentInjury {
    void *actor, *top, *root;
    MuscleInjury injury;
    float age;
    bool bossFlinch;
} g_recent[kMaxMen];
int g_recentCount = 0;

void save_injury(const Doll& d) {
    const MuscleInjury& injury = d.reaction.injury;
    if (!d.reaction.bossFlinch && *std::max_element(std::begin(injury.loss), std::end(injury.loss)) <= 0.0f)
        return;
    int index = g_recentCount;
    if (index < kMaxMen)
        ++g_recentCount;
    else {
        index = 0;
        for (int i = 1; i < g_recentCount; ++i)
            if (g_recent[i].age > g_recent[index].age)
                index = i;
    }
    g_recent[index] = { d.character, d.skel.top, d.skel.node[0], injury, 0, d.reaction.bossFlinch };
}

bool boss_recovering(void* actor, const GameSkeleton& skel) {
    for (int i = 0; i < g_recentCount; ++i) {
        const RecentInjury& hit = g_recent[i];
        if (hit.actor == actor && hit.bossFlinch && hit.top == skel.top && hit.root == skel.node[0])
            return true;
    }
    return false;
}

void restore_injury(Doll& d) {
    for (int i = 0; i < g_recentCount; ++i) {
        const RecentInjury& old = g_recent[i];
        if (old.actor != d.character)
            continue;
        if (!d.reaction.bossFlinch && old.top == d.skel.top && old.root == d.skel.node[0]) {
            d.reaction.injury = old.injury;
            d.reaction.injury.heal(old.age);
        }
        g_recent[i] = g_recent[--g_recentCount];
        return;
    }
}

void forget_reactions() {
    g_recentCount = 0;
    for (auto& h : g_seen)
        h.actor = nullptr;
}

void age_observations(float dt) {
    for (int i = g_recentCount - 1; i >= 0; --i)
        if ((g_recent[i].age += dt) >= (g_recent[i].bossFlinch ? 0.65f : MuscleInjury::limit / MuscleInjury::recovery))
            g_recent[i] = g_recent[--g_recentCount];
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
        // Take the first useful pair even in bullet time. Once velocity
        // is available, keep the 4 ms sampling window to limit noise and work.
        if (h.count && (h.age <= kMinPoseInterval || (h.count == 2 && h.age < 0.004f)))
            return; // repeated draws of the same frame have zero age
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
        if (h.count < 2 || h.age > 0.12f || !(h.interval > kMinPoseInterval && h.interval < 0.12f) ||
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
    bool first = !a.IsDynamic();
    const Body& foot = first ? b : a;
    const Body& ground = first ? a : b;
    float up = first ? m.mWorldSpaceNormal.GetY() : -m.mWorldSpaceNormal.GetY();
    ObjectLayer layer = foot.GetObjectLayer();
    if (up < 0.6f || m.mPenetrationDepth < -0.003f || layer < kDollLayers || layer >= kGunLayers || !(layer & 1))
        return;
    Doll& d = g_doll[(layer - kDollLayers) / 2];
    if (d.reaction.active && d.born == foot.GetUserData()) {
        BodyID support = !d.rider.floor.IsInvalid() ? d.rider.floor : d.level.IsInvalid() ? d.floor : d.level;
        if (ground.GetID() != support)
            return;
        int k = foot.GetID() == d.body[kFootR] ? 0 : foot.GetID() == d.body[kFootL] ? 1 : -1;
        if (k < 0)
            return;
        ReactionFoot& f = d.reaction.foot[k];
        for (uint j = 0; j < m.mRelativeContactPointsOn1.size(); ++j) {
            Vec3 p(first ? m.GetWorldSpaceContactPointOn1(j) : m.GetWorldSpaceContactPointOn2(j));
            if ((foot.GetPointVelocity(RVec3(p)) - ground.GetPointVelocity(RVec3(p))).GetY() > 0.45f)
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

float muscle_strength(const Doll& d, int part) {
    return 1.0f - d.reaction.injury.loss[part];
}

void injure_muscles(Doll& d, int part, Vec3Arg point, float damage) {
    if (part == kHead)
        return; // neck response has a separate impulse limit
    float severity = Clamp(damage / 12.0f, 0.0f, 1.0f);
    auto strain = [&](int joint, float amount) {
        float& loss = d.reaction.injury.loss[joint];
        // Repeated pellets can exhaust some of the remaining strength.
        // Preserve enough tone for a voluntary movement even at saturation.
        loss = min(MuscleInjury::limit, loss + (1.0f - loss) * severity * amount);
    };
    if (part == kTorso || part == kPelvis) {
        strain(kTorso, part == kPelvis ? 0.23f : 0.16f);
    } else if (part >= kUpLegR) {
        int thigh = part >= kUpLegL ? kUpLegL : kUpLegR;
        int knee = thigh + 1;
        bool joint = point.GetX() != FLT_MAX &&
            (point - reaction_at(d, knee)).LengthSq() < 0.105f * 0.105f;
        strain(thigh, part == thigh ? 0.39f : 0.08f);
        strain(knee, joint ? 0.55f : part == knee ? 0.38f : 0.16f);
        strain(thigh + 2, part == thigh + 2 ? 0.42f : 0.10f);
    } else {
        int shoulder = part >= kUpArmL ? kUpArmL : kUpArmR;
        strain(shoulder, part == shoulder ? 0.54f : 0.12f);
        strain(shoulder + 1, part == shoulder + 1 ? 0.49f : 0.14f);
        strain(shoulder + 2, part == shoulder + 2 ? 0.55f : 0.12f);
    }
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
    r.velocity -= d.support_velocity();
}

void balance_start(Doll& d) {
    Reaction& r = d.reaction;
    restore_injury(d);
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
    r.fatalPower = 0;
    r.fatalArms = 0;
    if (!r.active)
        return;
    reset_support(d);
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
    d.reaction.firing = 0;
    if (!d.down)
        return;
    save_injury(d);
    resume_fall(d);
    d.rise.door = d.reaction.doorKey != nullptr;
    // A survivor flexes at the knees as the support gives way. The regular
    // knockdown path releases these drives after kBraceTime or on death.
    for (int k = 0; k < 2; ++k) {
        bool hurt = d.reaction.foot[k].flinch > 0;
        brace_limb(d, k ? kLoLegL : kLoLegR, hurt ? 74.0f : 45.0f, hurt ? 78.0f : 54.0f);
    }
    game_log("reaction fall %p steps %d", d.character, d.reaction.steps);
    start_protection(d);
}

int gripping_hands(Doll& d) {
    if (!config_hold_weapon_on_death())
        return 0;
    Reaction& r = d.reaction;
    r.fatalHeld = game_weapon_id(d.character);
    bool pair = weapon_single(r.fatalHeld) != r.fatalHeld;
    if (!pair && !one_handed(r.fatalHeld) && !long_gun(r.fatalHeld))
        return 0;
    int hands = 0;
    for (int hand : {kHandR, kHandL}) {
        if ((hand == kHandL && !pair) || r.lastPart == hand || r.injury.loss[hand] >= .12f ||
            (d.support.hand == hand && d.support.palm) ||
            (r.arms.hand == hand && r.arms.weight > .05f))
            continue;
        hands |= hand == kHandR ? 1 : 2;
    }
    return hands;
}

void end_living_reaction(Doll& d, float follow) {
    Reaction& r = d.reaction;
    d.down = false;
    r.firing = 0;
    r.fatalMotion = config_fatal_reactions() != 0;
    // On a first-shot kill the cached velocity predates the impulse.
    // Read it back once, without applying the hit a second time.
    if (r.fatalMotion)
        reaction_com(d);
    // Gameplay death is immediate. A short physical follow-through is
    // possible only on a fresh trunk wound while still upright.
    if (follow > 0 || r.sinceHit > 0.15f || r.lastPart < 0 || r.lastPart == kHead ||
        r.strength >= 36.0f || horizontal(r.velocity).Length() > 2.45f ||
        reaction_at(d, kPelvis).GetY() - d.floor_y < 0.60f * r.height) {
        stop_muscles(d);
        return;
    }
    r.deathAge = d.age;
    int hands = gripping_hands(d);
    if (r.lastPart != kTorso && r.lastPart != kPelvis) {
        // A limb hit can end all balance control while a healthy hand
        // still has a brief residual grip. The weapon drives its decay.
        stop_muscles(d);
        r.fatalArms = hands;
        r.fatalPower = hands ? .55f : 0;
        return;
    }
    r.fatalArms = hands;
    r.fatalTime = r.lastPart == kPelvis ? 0.77f : 0.55f;
    if (r.fatalMotion) {
        // No recovery stride after a foot lands. A first hit can arrive
        // before any ground contacts have been reported by the solver.
        float speed = horizontal(r.velocity).Length();
        r.catchStep = r.moving < 0 && speed > .35f;
        float injury = max(r.injury.leg(0), r.injury.leg(1)) + r.injury.loss[kTorso];
        float load = .38f * smooth((r.strength - 18.0f) / 18.0f) + .24f * smooth(speed / 2.45f) + .38f * injury;
        r.fatalTime *= Clamp(1.10f - load, .42f, 1.0f);
        // Keep the current torso lean and arm pose. The last effort
        // should not straighten the spine or raise a lowered gun.
        for (int i = kPelvis; i <= kHandL; ++i)
            r.rest[i] = g_world->GetBodyInterface().GetRotation(d.body[i]);
    }
    r.fade = r.fatalTime;
    r.fatalPower = 1;
    if (config_log())
        game_log("fatal %p part %d speed %.2f support %d swing %d fade %.3f weapon %d grip %d",
            d.character, r.lastPart, r.strength, r.contacts, r.moving, r.fatalTime, r.fatalHeld, r.fatalArms);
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

// Probe the arc above a stair riser, then require a landing for both
// ends of the sole. Reject a ledge even if the ankle alone would fit.
bool step_landing(const Doll& d, Vec3Arg start, Vec3& to, float& slope) {
    Vec3 up = Vec3::sAxisY();
    float floor = d.floor_y;
    slope = 0;
    if (!d.level.IsInvalid()) {
        float fraction;
        Vec3 normal;
        Vec3 way = horizontal(to - start);
        if (way.LengthSq() > 0.0001f && meets(d, start + up * 0.135f, way, fraction, normal))
            to = start + way * max(0.0f, fraction - 0.12f / way.Length());
        float sample[3];
        for (int end : {-1, 0, 1}) {
            Vec3 check = to + d.reaction.forward * (0.035f + 0.09f * end);
            check.SetY(d.floor_y + 0.26f);
            float depth = floor_below(d, check, 0.46f);
            if (!(depth >= 0.08f && depth <= 0.44f))
                return false;
            sample[end + 1] = check.GetY() - depth;
        }
        float heel = sample[0], toe = sample[2];
        floor = sample[1];
        if (std::abs(toe - heel) > 0.085f || std::abs((toe + heel) * .5f - floor) > 0.025f)
            return false;
        if (std::abs(toe - heel) > 0.006f)
            slope = ATan2(heel - toe, 0.18f);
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
    // A lateral shove may leave only the outside foot planted. Move
    // the free foot past it diagonally if the shins have room to pass.
    bool cross = !both && across * (leg ? 1 : -1) > 0.27f && std::abs(ahead) < 0.18f;
    Vec3 aheadOfBody = capture + horizontal(r.velocity) * 0.12f - r.forward * 0.055f;
    for (int attempt = 0; attempt < 3; ++attempt) {
        int side = both && attempt == 2 ? 1 - leg : leg;
        ReactionFoot& f = r.foot[side];
        Vec3 plant = r.foot[1 - side].ankle;
        float outward = side ? -1.0f : 1.0f;
        Vec3 goal = aheadOfBody + r.right * (outward * 0.12f);
        float gap = (goal - plant).Dot(r.right) * outward;
        goal += r.right * (outward * (Clamp(gap, 0.17f, 0.40f) - gap));
        if (cross && !attempt) {
            float route = (f.ankle - plant).Dot(r.forward) >= 0 ? 1.0f : -1.0f;
            goal = plant - r.right * (0.11f * outward) + r.forward * (0.30f * route);
        }
        Vec3 way = horizontal(goal - f.ankle);
        float reach = 0.47f - 0.20f * r.injury.leg(side);
        if (way.LengthSq() > reach * reach)
            way *= reach / way.Length();
        if (attempt == 1 && !cross)
            way *= 0.58f;
        if (attempt == 2 && !both)
            way = way * 0.55f + r.right * (0.09f * outward);
        if (both && way.LengthSq() < 0.085f * 0.085f)
            continue;
        goal = f.ankle + way;
        float slope;
        if (!step_landing(d, f.ankle, goal, slope))
            continue;
        way = horizontal(goal - f.ankle);
        float length = way.Length();
        if (both && length < 0.085f)
            continue;
        if (cross && !attempt && std::abs((goal - plant).Dot(r.forward)) < .24f)
            continue;
        if (attempt && way.Dot(error) <= 0)
            continue;
        f.from = f.ankle;
        f.to = goal;
        f.slope = slope;
        float turn = smooth((std::abs(across) - 0.18f) / 0.20f);
        f.yaw = (across < 0 ? -1 : 1) * turn * 0.24f;
        f.lifted = !(r.contacts & (1 << side));
        r.moving = side;
        r.stride = 0;
        r.period = Clamp(0.125f + 0.22f * length, 0.13f, 0.235f);
        r.alternates += attempt != 0;
        return;
    }
    // Do not probe a blocked route again on every physics tick.
    r.lastStep = d.age;
}

// A buckling knee need not cost the shooter his aim. Stop when the
// torso turns over, he hits the ground or he goes over a ledge.
bool can_aim_falling(const Doll& d, Vec3Arg hips, float upright) {
    int part = d.reaction.lastPart;
    return (part >= kUpLegR || part == kTorso || part == kPelvis) &&
        upright > 0.40f && hips.GetY() > d.floor_y + 0.30f && d.ground >= d.floor_y - 0.18f;
}

void balance_step(Doll& d) {
    Reaction& r = d.reaction;
    if (!r.fatalMotion)
        r.injury.heal(kStep);
    reaction_com(d);
    Vec3 up = Vec3::sAxisY();
    Vec3 hips = reaction_at(d, kPelvis);
    float power = d.down ? 1.0f : smooth(r.fade / r.fatalTime);
    if (!d.down)
        r.fatalPower = power;
    float g = max(1.0f, -g_world->GetGravity().GetY());
    Vec3 capture = r.center + horizontal(r.velocity) * Sqrt(Clamp(r.center.GetY() - d.ground, 0.35f, 1.3f) / g);
    for (int k = 0; k < 2; ++k)
        r.foot[k].ankle = reaction_at(d, k ? kFootL : kFootR);
    if (!r.fatalMotion)
        choose_step(d, capture);
    else if (r.catchStep && r.contacts && d.age - r.deathAge < .12f) {
        choose_step(d, capture);
        r.catchStep = false;
    }

    Vec3 stand = (r.foot[0].ankle + r.foot[1].ankle) * 0.5f + r.forward * 0.052f;
    if (r.contacts == 3)
        stand += (r.foot[0].ankle - r.foot[1].ankle) * (r.legLoad[0] - 0.5f);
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
        if (r.contacts != 3)
            cap *= 1.0f - 0.45f * r.injury.leg(r.contacts == 2);
        if (accel.Length() > cap)
            accel *= cap / accel.Length();
        float mass = 0;
        for (float m : kMass)
            mass += m;
        Vec3 thrust = accel * (mass * power);
        bi.AddForce(d.body[kPelvis], thrust, RVec3(r.center));
        for (int k = 0; k < 2; ++k)
            if (r.contacts & (1 << k))
                bi.AddForce(d.body[k ? kFootL : kFootR], -thrust * r.legLoad[k], RVec3(r.center));
    }

    Quat goal[RAGDOLL_PARTS];
    float bend = Clamp(-r.kick.Dot(r.forward) * 0.22f, -0.16f, 0.30f);
    if (r.arms.part == kPelvis)
        bend += 0.35f * r.injury.loss[kTorso];
    float tilt = Clamp(r.kick.Dot(r.right) * 0.14f, -0.18f, 0.18f);
    Quat recoil = Quat::sRotation(r.right, bend) * Quat::sRotation(r.forward, tilt);
    goal[kPelvis] = r.rest[kPelvis];
    if (r.moving >= 0 && r.foot[r.moving].yaw != 0) {
        float turn = r.foot[r.moving].yaw * Sin(JPH_PI * min(1.0f, r.stride / r.period));
        goal[kPelvis] = Quat::sRotation(up, turn) * goal[kPelvis];
    }
    for (int i = kTorso; i < kUpLegR; ++i)
        goal[i] = recoil * r.rest[i];

    // On a missed catch step the hips can stay high while the chest
    // pitches forward. Yield with both knees and right the chest before
    // the legs reach full extension, even after the initial flinch.
    float upright = (reaction_at(d, kHead) - hips).NormalizedOr(up).GetY();
    float high = smooth(((hips.GetY() - d.floor_y) / max(.1f, r.height) - .62f) / .15f);
    float yieldKnees = high * smooth((.90f - upright) / .19f);
    // The leg carrying weight yields first. The moving foot keeps its
    // original arc and cannot generate a second catch step.
    float sink = r.fatalMotion ? smooth((1.0f - power) / .80f) : 0;
    for (int k = 0; k < 2; ++k) {
        int root = k ? kUpLegL : kUpLegR;
        ReactionFoot& f = r.foot[k];
        Vec3 ankle = f.ankle;
        bool swing = r.moving == k;
        if (swing) {
            r.stride += kStep;
            float t = min(1.0f, r.stride / r.period);
            float lift = 0.125f + 0.48f * Clamp(f.to.GetY() - f.from.GetY(), 0.0f, 0.18f);
            ankle = f.from + (f.to - f.from) * smooth(t) + up * (lift * Sin(JPH_PI * t));
        } else {
            float rise = f.samples ? f.contact.GetY() - d.floor_y : 0.0f;
            if (std::abs(rise) < .01f || std::abs(rise) > .19f)
                rise = 0;
            ankle.SetY(d.floor_y + rise + kAnkleHeight);
        }
        f.flinch = max(0.0f, f.flinch - kStep);
        float soften = max(smooth(f.flinch / 0.32f), r.injury.loss[root + 1]);
        Vec3 pivot = hips + goal[kPelvis] * d.joint[root].anchor;
        float heightError = d.floor_y + f.height - hips.GetY() - .17f * yieldKnees;
        float lift = r.fatalMotion ? .06f * power : .17f;
        pivot.SetY(pivot.GetY() + Clamp(heightError * 0.85f, -0.07f, lift) - 0.025f * soften);
        Vec3 upper, lower;
        const Joint& knee = d.joint[root + 1];
        Vec3 span = ankle - pivot;
        float flex = DegreesToRadians(20.0f + max(23.0f * soften, 45.0f * yieldKnees));
        if (sink > 0 && !swing && (r.contacts & (1 << k)))
            flex += DegreesToRadians((36.0f + 16.0f * r.legLoad[k] + 30.0f * soften) * sink);
        float reach = Sqrt(f.upper*f.upper + f.lower*f.lower + 2*f.upper*f.lower*Cos(flex));
        if (span.Length() > reach)
            span *= reach / span.Length();
        two_link(f.upper, f.lower, knee.swing, span, r.forward, upper, lower);
        Vec3 axis = upper.Cross(lower).NormalizedOr(r.right);
        goal[root] = (basis(upper, axis) * knee.frame1).Normalized();
        goal[root + 1] = (basis(lower, axis) * knee.frame2).Normalized();
        goal[root + 2] = swing ? f.flat : balance * f.flat;
        if (f.slope != 0)
            goal[root + 2] = Quat::sRotation(r.right, f.slope) * goal[root + 2];
        if (swing) {
            BodyInterface& bi = g_world->GetBodyInterface();
            Vec3 speed = bi.GetLinearVelocity(d.body[root + 2]);
            speed -= d.support_velocity();
            Vec3 drive = (ankle - f.ankle) * 2400.0f - speed * 90.0f;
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
    int held = r.fatalMotion ? r.fatalHeld : game_weapon_id(d.character);
    bool aiming = d.down && (stable || can_aim_falling(d, hips, upright));
    r.firing = r.fatalMotion ? 0 : arm_targets(r.arms, d, kStep, held, aiming, goal, r.aim);
    // Let the damaged arm sag under its own weight. The aim check above
    // still compares the actual muzzle with the intended line of fire.
    // Protective reaches and the palm covering a wound take priority.
    for (int root : {kUpArmR, kUpArmL}) {
        float sag = r.injury.loss[root] * 0.28f + r.injury.loss[root + 1] * 0.13f;
        if (r.arms.hand == root + 2)
            sag *= 1.0f - r.arms.weight;
        if (sag > 0) {
            Quat lower = Quat::sRotation(r.right, sag);
            for (int i = root; i <= root + 2; ++i)
                goal[i] = lower * goal[i];
        }
    }
    reach_support(d, goal, held);
    Quat pelvis = g_world->GetBodyInterface().GetRotation(d.body[kPelvis]).SLERP(goal[kPelvis], 0.15f);
    for (int i = 1; i < RAGDOLL_PARTS; ++i) {
        bool arm = i >= kUpArmR && i <= kHandL;
        bool leg = i >= kUpLegR;
        bool ankle = i == kFootR || i == kFootL;
        float cap = arm ? 52.0f : ankle ? 105.0f : leg ? 245.0f : i == kTorso ? 210.0f : 38.0f;
        float hz = leg ? 11.0f : arm ? 9.0f : 7.0f;
        if (i == kTorso)
            cap += 100.0f * yieldKnees;
        if (r.fatalMotion && arm && d.support.hand != (i < kUpArmL ? kHandR : kHandL))
            cap *= .42f * power;
        float strength = muscle_strength(d, i);
        if (leg) {
            float yield = smooth(r.foot[i >= kUpLegL].flinch / 0.32f);
            hz -= max(3.0f * yield, 5.0f * (1.0f - strength));
            strength = min(strength, 1.0f - 0.30f * yield);
        } else if (arm)
            hz *= 0.50f + 0.50f * strength;
        cap *= strength;
        Quat parent = kBoneParent[i] == kPelvis ? pelvis : goal[kBoneParent[i]];
        Quat local = parent.Conjugated() * goal[i];
        muscle(d, i, local.Normalized(), hz, cap * power);
    }
}

void balance_result(Doll& d) {
    Reaction& r = d.reaction;
    if (r.doorKey && d.age >= .35f && d.age - kStep < .35f && config_log())
        game_log("door travel %p actor %p controller %.3f m drawn %d", r.doorKey, d.character,
                 horizontal(d.rise.feet - r.doorStart).Length(), d.drawn);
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
    // Redistribute the existing thrust. Never ask a hovering foot to
    // carry weight or weaken both sides because one knee was hit.
    float shift = (r.injury.leg(1) - r.injury.leg(0)) * 0.35f;
    r.legLoad[0] = r.contacts == 3 ? 0.5f + shift : float(r.contacts == 1);
    r.legLoad[1] = r.contacts == 3 ? 1.0f - r.legLoad[0] : float(r.contacts == 2);
    // The last step has less force to set the foot down. Wait another
    // few ticks for real contact before giving up on the landing.
    float landingGrace = r.fatalMotion ? .15f : .09f;
    if (r.moving >= 0 && r.stride > r.period * 0.72f &&
        ((r.contacts & (1 << r.moving)) || r.stride > r.period + landingGrace)) {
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
    if (!d.cab.key && !d.level.IsInvalid() && over_floor(d, d.last))
        d.over = d.last;
    if (r.contacts)
        r.stanceHeight = max(r.stanceHeight, min(elevation, r.height));
    // Blast and contact knockdowns enter drop_balance directly. Only
    // suppress loss of balance from a surviving boss's bullet reaction.
    bool flinch = d.down && r.bossFlinch;
    // Keep the first bracing step and let the articulated body carry
    // the rest of a strong counterpush, without a second impulse.
    if (d.down && r.doorFall && d.age >= .16f) {
        drop_balance(d);
        return;
    }
    float unsupportedLimit = r.fatalMotion ? .10f : .30f;
    if (!flinch && (elevation < r.stanceHeight * 0.63f || vertical < 0.46f || r.unsupported > unsupportedLimit)) {
        game_log("reaction balance lost %p t %.3f height %.3f stance %.3f up %.3f unsupported %.3f",
            d.character, d.age, elevation, r.stanceHeight, vertical, r.unsupported);
        r.bulletFall = d.down;
        drop_balance(d);
        return;
    }
    if (!d.down)
        return;
    bool quiet = r.contacts && r.moving < 0 && vertical > 0.86f && horizontal(r.velocity).Length() < 0.58f;
    r.quiet = quiet ? r.quiet + kStep : 0;
    r.recover = max(0.0f, r.recover - kStep);
    if (r.recover <= 0 && (flinch || r.blend > 0 || r.quiet >= 0.05f || r.sinceHit > 1.15f))
        r.blend = min(1.0f, r.blend + kStep / (flinch ? 0.12f : 0.16f));
    if (r.blend >= 1.0f) {
        save_injury(d);
        destroy(d);
    }
}

void blend_to_pose(Doll& d, Mat44Arg anchor, Mat44* desired, bool write, Mat44* world, float w) {
    if (w > 0) {
        Mat44 original[RAG_MAX_NODES];
        frozen_world(d, anchor, original);
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            if (d.skel.part[i] < 0 || d.body[i].IsInvalid())
                continue;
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

void reaction_pose(Doll& d, Mat44Arg anchor, Mat44* desired, bool write, Mat44* world) {
    blend_to_pose(d, anchor, desired, write, world, smooth(d.reaction.blend));
}

void follow_reaction(Doll& d, float seconds) {
    // A closing door hides the opener just as the impact starts. His
    // controller pose and the two room meshes are still available.
    if ((!d.drawn && (!d.reaction.doorKey || d.level.IsInvalid())) || !(seconds > 0))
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
    bool door = d.reaction.doorKey && !d.level.IsInvalid();
    if (door && delta.LengthSq() > Square(.24f))
        delta = delta.Normalized() * .24f;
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
            float floor = floor_below(d, check + Vec3(0, 0.26f, 0), 0.46f);
            if (floor < 0.08f || floor > 0.44f)
                return;
        }
    }
    Vec3 to = feet + delta;
    float a[] = { feet.GetX(), feet.GetY(), feet.GetZ() };
    float b[] = { to.GetX(), to.GetY(), to.GetZ() };
    if (door ? game_door_shift(d.character, a, b) : game_knock_shift(d.character, a, b))
        d.rise.feet = to;
}
