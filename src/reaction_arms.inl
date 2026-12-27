// Part of ragdoll.cpp. These are targets for the joint motors, not pose
// overrides. A blocked or overloaded limb can stay short of its target.

float wound_severity(ReactionArms& a, int part, Vec3Arg point, float damage, int weapon) {
    if (weapon != 6 && weapon != 7 && weapon != 11)
        return damage;
    ReactionArms::Group* oldest = a.group;
    for (auto& g : a.group) {
        if (g.remaining > 0 && g.part == part && g.weapon == weapon &&
            (g.point - point).LengthSq() < 0.15f * 0.15f) {
            g.damage += damage;
            return g.damage;
        }
        if (g.remaining < oldest->remaining)
            oldest = &g;
    }
    *oldest = { part, weapon, point, 0.05f, damage };
    return damage;
}

void arm_wound(ReactionArms& a, const Doll& d, int part, Vec3Arg point, Vec3Arg dir, float damage, int weapon) {
    if ((part != kTorso && part != kPelvis) || !(damage > 0) || d.body[part].IsInvalid())
        return;
    Mat44 inv = body_matrix(d.body[part]).InversedRotationTranslation();
    Vec3 start = d.axis_a[part], end = d.axis_b[part];
    Vec3 axis = end - start;
    Vec3 outward = inv.Multiply3x3(-dir).NormalizedOr(Vec3::sAxisZ());
    // FLT_MAX means the engine reported a bone without a useful shot ray.
    // Estimate a point on the entry side before doing any vector arithmetic.
    Vec3 skin = (start + end) * 0.5f + outward * kRadius[part];
    if (point.GetX() != FLT_MAX) {
        Vec3 local = inv * point;
        if ((local - skin).LengthSq() < 0.65f * 0.65f)
            skin = local;
    }
    float along = Clamp((skin - start).Dot(axis) / max(axis.LengthSq(), 1.e-6f), 0.0f, 1.0f);
    Vec3 center = start + along * axis;
    Vec3 normal = (skin - center).NormalizedOr(outward);
    skin = center + normal * Clamp((skin - center).Length(), kRadius[part], kRadius[part] + 0.04f);
    float severity = wound_severity(a, part, skin, damage, weapon);
    if (severity > a.severity) {
        // A hit on another limb or a weaker wound must not restart a
        // two-handed weapon's entire recovery during a burst.
        a.age = 0;
        a.severity = severity;
        a.part = part;
        a.point = skin;
        a.normal = normal;
    }
}

// Keep the elbow out of the rib cage. Build both sides of the elbow in
// its hinge frame, preserving any roll authored into the forearm bone.
void cover_wound(ReactionArms& a, const Doll& d, Mat44Arg chest, Vec3Arg right, Vec3Arg up,
                 bool gripping, float dt, Quat* target) {
    int shoulder = a.hand - 2, elbow = a.hand - 1;
    const Joint& hinge = d.joint[elbow];
    Vec3 side = a.hand == kHandR ? right : -right;
    Mat44 hit = a.part == kTorso ? chest : body_matrix(d.body[a.part]);
    Vec3 normal = hit.Multiply3x3(a.normal);
    Vec3 pivot = chest * d.joint[shoulder].anchor;
    a.goal = hit * a.point;
    // The trigger hand needs clearance for the grip. The fingers extend
    // from the wrist toward the wound, not through the torso.
    Vec3 palm = a.goal + normal * (gripping ? 0.085f : 0.038f);
    Vec3 across = side - side.Dot(normal) * normal;
    Vec3 span = palm + across * 0.043f - pivot;
    Vec3 pole = side * 0.85f - up + normal * 0.25f;
    // Reaching straight for a shoulder blade would rotate the shoulder
    // past its stop. Approach the back around the waist instead, keeping
    // the elbow outside the ribs and the original wound for diagnostics.
    Vec3 forward = right.Cross(up);
    float rear = smooth((-normal.Dot(forward) - 0.10f) / 0.55f);
    if (rear > 0 && a.part == kTorso) {
        Vec3 waist = chest.GetTranslation();
        float offset = Clamp((a.goal - waist).Dot(side), 0.0f, 0.08f);
        Vec3 around = waist + side * offset - forward * (gripping ? 0.236f : 0.183f);
        span += rear * (around - pivot - span);
        pole += rear * (side * 0.8f - up * 0.15f - forward * 0.9f - pole);
    }
    float upperLength = hinge.anchor.Length(), lowerLength = d.joint[a.hand].anchor.Length();
    Vec3 upper, lower;
    two_link(upperLength, lowerLength, hinge.swing, span, pole, upper, lower);
    a.wrist = pivot + upper * upperLength + lower * lowerLength;
    Vec3 bend = upper.Cross(lower).NormalizedOr(upper.GetNormalizedPerpendicular());
    Quat arm = basis(upper, bend) * hinge.frame1;
    Quat fore = basis(lower, bend) * hinge.frame2;
    // +Z is the barrel/finger direction. Keep it tangential to the skin
    // and angle a held barrel away from the body.
    Vec3 tangent = (lower - lower.Dot(normal) * normal).NormalizedOr(normal.GetNormalizedPerpendicular());
    Vec3 fingers = (tangent + normal * (gripping ? 0.42f : 0.0f)).Normalized();
    Vec3 back = (normal - normal.Dot(fingers) * fingers).Normalized();
    Vec3 roll = a.hand == kHandR ? Vec3::sAxisY() : -Vec3::sAxisY();
    Quat hand = basis(fingers, back) * basis(Vec3::sAxisZ(), roll).Conjugated();

    // Blend in chest space: switching to a worse wound should take time,
    // following the same wound on a rotating chest should not.
    Quat inverse = rotation_of(chest).Conjugated();
    Quat desired[3] = { arm, fore, hand };
    for (int i = 0; i < 3; ++i) {
        Quat local = (inverse * desired[i]).Normalized();
        a.turn[i] = a.weight <= 0.04f ? local : a.turn[i].SLERP(local, min(1.0f, dt * 13.0f)).Normalized();
        Quat& q = target[shoulder + i];
        q = q.SLERP(target[kTorso] * a.turn[i], a.weight).Normalized();
    }
}

bool long_gun(int held) {
    return held == 6 || held == 7 || held == 10 || held == 11 || held == 14 || held == 15;
}

bool one_handed(int held) {
    return held == 3 || held == 5 || held == 8;
}

int arm_targets(ReactionArms& a, const Doll& d, float dt, int held, bool steady, Quat* target, Vec3& aim) {
    a.age += dt;
    for (auto& g : a.group)
        g.remaining = max(0.0f, g.remaining - dt);
    aim = Vec3::sZero();
    if (d.body[kTorso].IsInvalid() || d.body[kUpArmR].IsInvalid() || d.body[kUpArmL].IsInvalid())
        return 0;
    Mat44 chest = body_matrix(d.body[kTorso]);
    Vec3 up = chest.Multiply3x3(d.axis_b[kTorso] - d.axis_a[kTorso]).NormalizedOr(Vec3::sAxisY());
    Vec3 right = chest.Multiply3x3(d.joint[kUpArmR].anchor - d.joint[kUpArmL].anchor);
    right = (right - up * up.Dot(right)).NormalizedOr(up.GetNormalizedPerpendicular());
    Vec3 forward = right.Cross(up);
    bool pair = weapon_single(held) != held;
    bool single = one_handed(held);
    bool longGun = long_gun(held);
    // A hit can arrive mid-stride with the gun lowered. Raise the arm
    // through the shoulder motors. The actual muzzle still has to follow
    // before firing. Turn both sides together to preserve a long gun's grip.
    if (single || pair || longGun) {
        Quat turn = target[kTorso] * rotation_of(chest).Conjugated();
        for (int h : { kHandR, kHandL }) {
            if (h == kHandL && !pair)
                break;
            Vec3 barrel = turn.Conjugated() * (target[h] * Vec3::sAxisZ());
            float down = -barrel.Dot(up);
            if (down <= 0.0f)
                continue;
            float lift = Clamp(ATan2(down, barrel.Dot(forward)) - 0.55f, 0.0f, 1.25f);
            Quat raise = Quat::sRotation(turn * right, -lift);
            for (int i = h - 2; i <= (longGun ? kHandL : h); ++i)
                target[i] = (raise * target[i]).Normalized();
        }
    }

    float severe = smooth((a.severity - 5.0f) / 4.0f);
    float release = 0.55f + 0.15f * severe;
    if (a.part >= 0 && a.age < release) {
        // Prefer a free hand. If both are occupied keep the selected side
        // throughout the volley unless an equipment change frees the left.
        if (a.hand < 0 || (a.hand == kHandR && held && !pair)) {
            Vec3 point = body_matrix(d.body[a.part]) * a.point;
            a.hand = ((!held || pair) && (point - chest.GetTranslation()).Dot(right) > 0.04f) ? kHandR : kHandL;
            a.reach = 0;
        }
        if (d.constraint[a.hand - 2] && d.constraint[a.hand - 1] && d.constraint[a.hand]) {
            float reachTime = 0.14f + 0.04f * severe;
            // Start the support arm back a little earlier. A rushed swing
            // overshoots the fore-end and loses the grip again.
            float returnTime = (longGun ? 0.25f : 0.17f) + 0.01f * severe;
            a.reach = min(a.reach + dt / reachTime, Clamp((release - a.age) / returnTime, 0.0f, 1.0f));
            a.weight = smooth(a.reach);
            cover_wound(a, d, chest, right, up, pair, dt, target);
            if (longGun) {
                float lowerWeight = min(a.weight, smooth((release - 0.10f - a.age) / returnTime));
                Quat lower = Quat::sRotation(right, lowerWeight * 0.12f);
                for (int i = kUpArmR; i <= kHandR; ++i)
                    target[i] = (lower * target[i]).Normalized();
            }
        }
    } else if (a.part >= 0)
        a = ReactionArms();
    if (!steady || (!single && !pair && !longGun))
        return 0;
    if (longGun) {
        if (a.weight > 0 || d.body[kHandL].IsInvalid() || d.body[kHandR].IsInvalid())
            return 0;
        // Check the fore-end in the moving gun's frame. A whole-body lean
        // leaves a sound grip intact, a support hand still on its way back
        // does not yet support the weapon.
        auto wrist = [&](int h) {
            return target[kTorso] * d.joint[h - 2].anchor + target[h - 2] * d.joint[h - 1].anchor +
                   target[h - 1] * d.joint[h].anchor;
        };
        Vec3 offset = target[kHandR].Conjugated() * (wrist(kHandL) - wrist(kHandR));
        Vec3 grip = body_matrix(d.body[kHandR]) * offset;
        if ((body_matrix(d.body[kHandL]).GetTranslation() - grip).LengthSq() > 0.12f * 0.12f)
            return 0;
    }
    int allowed = 0;
    for (int h : { kHandR, kHandL }) {
        if ((h == kHandL && !pair) || (a.hand == h && a.weight > 0) || d.body[h].IsInvalid())
            continue;
        Vec3 line = body_matrix(d.body[h]).GetAxisZ();
        Vec3 wanted = target[h] * Vec3::sAxisZ();
        if (line.Dot(forward) < 0.45f || line.Dot(wanted) < 0.80f)
            continue;
        allowed |= h == kHandR ? 1 : 2;
        // Bias in the direction the wrist actually deviated. A small
        // residual sag remains while the other arm is protecting the wound.
        aim += (line - wanted) * 0.12f - up * (0.006f + a.weight * 0.010f);
    }
    if (allowed == 3)
        aim *= 0.5f;
    if (aim.LengthSq() > 0.06f * 0.06f)
        aim *= 0.06f / aim.Length();
    return allowed;
}
