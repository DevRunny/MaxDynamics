// A reach is only a target for the arm drives. The hand has to get
// there, make contact and carry the load through a yielding elbow.
void brace_contact(const Body& a, const Body& b, const ContactManifold& m) {
    const Body& part = a.IsDynamic() ? a : b;
    const Body& surface = a.IsDynamic() ? b : a;
    ObjectLayer layer = part.GetObjectLayer();
    if (layer < kDollLayers || layer >= kGunLayers || !(layer & 1) || m.mPenetrationDepth < -0.003f)
        return;
    Doll& d = g_doll[(layer - kDollLayers) / 2];
    Support& s = d.support;
    if (s.hand < 0 || !d.reaction.active || surface.GetID() != d.level || d.born != part.GetUserData())
        return;
    Vec3 normal = a.IsDynamic() ? -m.mWorldSpaceNormal : m.mWorldSpaceNormal;
    if (normal.Dot(s.normal) < 0.6f)
        return;
    // Each flag has one writer (one body pair) during the parallel solve.
    if (part.GetID() == d.body[s.hand])
        s.palm = true;
    if (part.GetID() == d.body[s.hand - 1])
        s.forearm = true;
    if (part.GetID() == d.body[s.hand - 2]) {
        Vec3 elbow = part.GetWorldTransform() * d.axis_b[s.hand - 2];
        for (uint j = 0; j < m.mRelativeContactPointsOn1.size(); ++j)
            if ((Vec3(m.GetWorldSpaceContactPointOn1(j)) - elbow).LengthSq() < Square(.115f))
                s.elbow = true;
    }
}

// Re-use the calibrated hinge frames. Keep the elbow a little bent at
// maximum reach so an impact can fold the arm instead of locking it.
void reach_arm(const Doll& d, int hand, Mat44Arg chest, Vec3Arg point, Vec3Arg normal,
               Quat* target, float weight, bool elbowFirst = false) {
    const Joint& hinge = d.joint[hand - 1];
    float a = hinge.anchor.Length(), b = d.joint[hand].anchor.Length();
    Vec3 pivot = chest * d.joint[hand - 2].anchor;
    Vec3 span = point - pivot;
    Vec3 out = (pivot - chest * d.joint[hand == kHandR ? kUpArmL : kUpArmR].anchor)
        .NormalizedOr(d.reaction.right);
    Vec3 up = chest.Multiply3x3(d.axis_b[kTorso] - d.axis_a[kTorso]).NormalizedOr(Vec3::sAxisY());
    if (span.LengthSq() > Square((a + b) * 0.96f))
        span = span.Normalized() * ((a + b) * 0.96f);
    Vec3 upper, lower;
    if (elbowFirst) {
        // Reaching behind the shoulder with the palm would turn the
        // elbow inside out. Let the back of the forearm take the load.
        upper = (out * .26f - up * .68f - normal * .85f).NormalizedOr(-up);
        lower = (normal - up * .18f + out * .12f).NormalizedOr(normal);
    } else
        two_link(a, b, hinge.swing, span, out * .86f - up * .65f + normal * .24f, upper, lower);
    Vec3 bend = upper.Cross(lower).NormalizedOr(upper.GetNormalizedPerpendicular());
    Vec3 fingers = (lower - normal * lower.Dot(normal)).NormalizedOr(normal.GetNormalizedPerpendicular());
    Vec3 roll = hand == kHandR ? Vec3::sAxisY() : -Vec3::sAxisY();
    Quat goals[] = {basis(upper, bend) * hinge.frame1, basis(lower, bend) * hinge.frame2,
        basis(fingers, normal) * basis(Vec3::sAxisZ(), roll).Conjugated()};
    Quat turn = target[kTorso] * chest.GetQuaternion().Conjugated();
    for (int i = 0; i < 3; ++i) {
        Quat& q = target[hand - 2 + i];
        q = q.SLERP((turn * goals[i]).Normalized(), weight).Normalized();
    }
}

bool find_support(const Doll& d, Support& s, int hand, Vec3Arg dir) {
    Vec3 from = reaction_at(d, hand - 2);
    float reach = d.joint[hand - 1].anchor.Length() + d.joint[hand].anchor.Length();
    Vec3 up = Vec3::sAxisY();
    const TransformedShape level = level_for_cast(d.level);
    // A wall first, then the top of a counter or rail. Never brace on
    // the floor while standing, a back face, or the far side of a wall.
    for (bool top : {false, true}) {
        Vec3 start = top ? from + dir * (reach * .54f) : from;
        Vec3 way = top ? -up * reach : dir * (reach + .07f) - up * .09f;
        float t;
        Vec3 n;
        if (!first_surface(level, start, way, t, n) || n.Dot(way) > -.06f || n.GetY() < -.15f)
            continue;
        Vec3 p = start + way * t;
        if (p.GetY() < d.floor_y + .48f || (p - from).LengthSq() > Square(reach + .08f))
            continue;
        s.hand = hand;
        s.point = p;
        s.normal = n;
        s.clearing = n.GetY() > .7f && reaction_at(d, hand).GetY() < p.GetY() + .10f;
        s.hold = .31f;
        return true;
    }
    return false;
}

void reach_support(Doll& d, Quat* goal, int held) {
    Support& s = d.support;
    Reaction& r = d.reaction;
    if ((!d.down && !r.fatalMotion) || d.level.IsInvalid() || r.blend > 0 ||
        (s.hand >= 0 && r.arms.hand == s.hand && r.arms.weight > .05f)) {
        if (s.hand >= 0)
            reset_support(d);
        return;
    }
    Vec3 drift = horizontal(r.velocity);
    bool unstable = drift.LengthSq() > .36f || (r.moving >= 0 && drift.LengthSq() > .09f);
    // A miss costs at most two short casts every five physics ticks.
    if (s.hand < 0) {
        if (!unstable || d.age < s.nextProbe)
            return;
        // A brief attempt while still planted. No late reaching on the
        // way down or repeated probes while falling past a ledge.
        if (r.fatalMotion && (r.fatalPower < .55f || r.unsupported > .05f))
            return;
        s.nextProbe = d.age + 5 * kStep;
        int hand = drift.Dot(r.right) > 0 ? kHandR : kHandL;
        if (r.arms.part >= 0 && r.arms.hand >= 0)
            hand = r.arms.hand == kHandR ? kHandL : kHandR;
        else if (held && weapon_single(held) == held && drift.Dot(r.right) < .35f)
            hand = kHandL;
        if (!find_support(d, s, hand, drift.Normalized()))
            return;
    }
    bool contact = s.touching();
    bool occupied = (r.fatalArms & (s.hand == kHandR ? 1 : 2)) != 0;
    s.elbow = s.palm = s.forearm = false;
    bool approaching = r.velocity.Dot(s.normal) < -.10f;
    if (contact && (approaching || unstable))
        s.hold = .12f;
    else
        s.hold -= kStep;
    Vec3 delta = reaction_at(d, s.hand - 2) - s.point;
    if (delta.LengthSq() > .75f * .75f || delta.Dot(s.normal) < -.02f)
        s.hold = 0;
    s.reach = Clamp(s.reach + kStep * (s.hold > 0 ? 11.0f : -8.0f), 0.0f, 1.0f);
    if (s.reach <= 0) {
        reset_support(d);
        return;
    }
    // A bearing wrist stays near the surface. The solver supplies all
    // traction, so it can also slide down or slip off the edge.
    Vec3 wrist = s.point + s.normal * (contact ? .015f : .024f);
    if (r.fatalMotion && contact && s.normal.GetY() < .70f) {
        // Follow the slipping hand along the wall. Only the contact
        // solver provides friction, even as the arm loses strength.
        Vec3 slip = reaction_at(d, s.hand) - wrist;
        wrist += slip - s.normal * slip.Dot(s.normal);
    }
    if (s.clearing) {
        Vec3 at = reaction_at(d, s.hand);
        if (at.GetY() >= s.point.GetY() + .085f)
            s.clearing = false;
        else {
            Vec3 away = horizontal(delta).NormalizedOr(-r.forward);
            wrist += Vec3::sAxisY() * .24f + away * .18f;
        }
    }
    if (s.normal.GetY() > .70f && !occupied) {
        // Lift before reaching across the lip. Apply the wrist effort
        // and its reaction at a common point, as for the swinging foot.
        // Sliding over the surface must come entirely from contact.
        BodyInterface& bi = g_world->GetBodyInterface();
        Vec3 at = reaction_at(d, s.hand);
        Vec3 speed = bi.GetLinearVelocity(d.body[s.hand]);
        if (d.cab.key)
            speed -= d.cab.velocity;
        Vec3 force = (wrist - at) * 1450.0f - speed * 60.0f;
        if (contact)
            force = s.normal * min(0.0f, force.Dot(s.normal));
        float cap = 152.0f * muscle_strength(d, s.hand - 2) * (s.hold > 0 ? 1.0f : s.reach);
        if (r.fatalMotion)
            cap *= r.fatalPower;
        if (force.LengthSq() > cap * cap)
            force *= cap / force.Length();
        bi.AddForce(d.body[s.hand], force, RVec3(at));
        bi.AddForce(d.body[kTorso], -force, RVec3(at));
    }
    bool elbowFirst = occupied || s.normal.Dot(r.forward) > .46f;
    reach_arm(d, s.hand, body_matrix(d.body[kTorso]), wrist, s.normal, goal, smooth(s.reach), elbowFirst);
    if (long_gun(held))
        r.firing = 0;
    else
        r.firing &= s.hand == kHandR ? 2 : 1;
}

void start_protection(Doll& d) {
    d.support.protecting = true;
    // Let the lower knee fold under the hips first. A weak knee offers
    // less resistance to the landing, even after the initial flinch.
    bool left = reaction_at(d, kLoLegL).GetY() < reaction_at(d, kLoLegR).GetY();
    int knee = left ? kLoLegL : kLoLegR;
    brace_limb(d, knee, 82.0f, 64.0f * muscle_strength(d, knee));
}

void end_protection(Doll& d) {
    if (!d.support.protecting)
        return;
    d.reaction.firing = 0;
    for (int i = kUpArmR; i <= kHandL; ++i) {
        if (d.joint[i].hinge)
            static_cast<HingeConstraint*>(d.constraint[i])->SetMotorState(EMotorState::Off);
        else {
            auto* c = static_cast<SwingTwistConstraint*>(d.constraint[i]);
            c->SetSwingMotorState(EMotorState::Off);
            c->SetTwistMotorState(EMotorState::Off);
        }
    }
    reset_support(d);
}

// After the feet give way, control only the limbs for the short bracing
// interval. The pelvis, spine and neck continue their free fall.
void protect_fall(Doll& d) {
    Reaction& r = d.reaction;
    r.firing = 0;
    Mat44 chest = body_matrix(d.body[kTorso]);
    Vec3 up = Vec3::sAxisY();
    Vec3 head = reaction_at(d, kHead);
    Vec3 hips = reaction_at(d, kPelvis);
    Vec3 travel = g_world->GetBodyInterface().GetLinearVelocity(d.body[kTorso]);
    if (d.cab.key)
        travel -= d.cab.velocity;
    Vec3 direction = horizontal(head - hips + travel * .17f)
        .NormalizedOr(d.reaction.forward);
    Vec3 right = (reaction_at(d, kUpArmR) - reaction_at(d, kUpArmL)).NormalizedOr(d.reaction.right);
    float effort = smooth((kBraceTime - d.age) / .16f);
    Quat goal[RAGDOLL_PARTS];
    int aiming = 0;
    if (can_aim_falling(d, hips, (head - hips).NormalizedOr(Vec3::sZero()).GetY())) {
        int held = game_weapon_id(d.character);
        // Keep the gun on its last upright line as the chest tips. Use
        // the same muzzle, grip and wound checks as a standing shot.
        for (int i = kTorso; i <= kHandL; ++i)
            goal[i] = r.rest[i];
        r.firing = arm_targets(r.arms, d, kStep, held, true, goal, r.aim);
        aiming = long_gun(held) && r.firing ? 3 : r.firing;
        // Try to raise a lowered pistol even if the wrist is not lined
        // up yet. The other arm can still cushion the fall.
        if (one_handed(held) && !(r.arms.hand == kHandR && r.arms.weight > 0))
            aiming = 1;
    }
    if (aiming == 1 || aiming == 2)
        d.support.hand = aiming == 1 ? kHandL : kHandR;
    else if (d.support.hand < 0)
        d.support.hand = right.Dot(direction) > 0 ? kHandR : kHandL;
    int lead = d.support.hand;
    goal[kTorso] = chest.GetQuaternion();
    for (int h : {kHandR, kHandL}) {
        if (aiming & (h == kHandR ? 1 : 2)) {
            for (int i = h - 2; i <= h; ++i) {
                Quat local = goal[kBoneParent[i]].Conjugated() * goal[i];
                muscle(d, i, local.Normalized(), 9.0f, 52.0f * effort * muscle_strength(d, i));
            }
            continue;
        }
        Vec3 side = h == kHandR ? right : -right;
        Vec3 shoulder = chest * d.joint[h - 2].anchor;
        Vec3 point = head + side * .17f + direction * .09f - up * .08f;
        Vec3 normal = up;
        if (h == lead) {
            Vec3 way = direction * .24f - up * .66f;
            float fraction;
            Vec3 n;
            if (!d.level.IsInvalid() && meets(d, shoulder, way, fraction, n) && n.Dot(way) < -.02f) {
                normal = n;
                point = shoulder + way * fraction + n * .025f;
            } else
                point = shoulder + way;
        }
        for (int i = h - 2; i <= h; ++i)
            goal[i] = g_world->GetBodyInterface().GetRotation(d.body[i]);
        reach_arm(d, h, chest, point, normal, goal, 1);
        for (int i = h - 2; i <= h; ++i) {
            Quat local = goal[kBoneParent[i]].Conjugated() * goal[i];
            float cap = i == h ? 8.0f : h == lead ? 39.0f : 24.0f;
            muscle(d, i, local.Normalized(), 6.0f, cap * effort * muscle_strength(d, i));
        }
    }
}
