// The normal tick identifies live opponents. Only visible models sample
// poses, and only the ones actually hit allocate Jolt bodies.
extern "C" void ragdoll_observe(void* actor) {
    float at[3], radius;
    if (!actor || actor == game_player() || !game_reactions_ready() ||
        find(actor) >= 0 || !game_knock_target(actor, at, &radius))
        return;
    ObservedPose* slot = g_seen;
    for (auto& h : g_seen) {
        if (h.actor == actor) {
            if (game_skeleton_matches(actor, &h.skel)) {
                h.seen = 0;
                return;
            }
            slot = &h;
            break;
        }
        if (!h.actor || (slot->actor && h.seen > slot->seen))
            slot = &h;
    }
    slot->actor = nullptr;
    if (game_skeleton(actor, &slot->skel)) {
        slot->actor = actor;
        slot->seen = slot->age = 0;
        slot->count = 0;
    }
}

extern "C" int ragdoll_reaction_count(void) {
    return g_balancing;
}

extern "C" int ragdoll_reacting(void* actor) {
    int i = find(actor);
    return i >= 0 && g_doll[i].down && g_doll[i].reaction.active && valid_owner(g_doll[i]);
}

extern "C" int ragdoll_reaction_aim(void* actor, float dir[3]) {
    int i = find(actor);
    if (i < 0)
        return -1;
    const Doll& d = g_doll[i];
    const Reaction& r = d.reaction;
    if (!d.down || (!r.active && !d.support.protecting) || !valid_owner(d))
        return -1;
    if (!r.active && r.firing) {
        Vec3 hips = reaction_at(d, kPelvis);
        if (!can_aim_falling(d, hips, (reaction_at(d, kHead) - hips).NormalizedOr(Vec3::sZero()).GetY()))
            return 0;
    }
    if (dir) {
        dir[0] = r.aim.GetX();
        dir[1] = r.aim.GetY();
        dir[2] = r.aim.GetZ();
    }
    return r.firing;
}

extern "C" int ragdoll_reaction_state(void* actor, ReactionState* out) {
    int i = find(actor);
    if (!out || i < 0 || !g_doll[i].reaction.active)
        return 0;
    const Doll& d = g_doll[i];
    const Reaction& r = d.reaction;
    const ReactionArms& a = r.arms;
    float gap = a.hand < 0 ? 0 : (reaction_at(d, a.hand) - a.wrist).Length();
    *out = {r.contacts, r.steps, a.hand, a.part, r.firing, !d.down, a.weight, gap, d.age, r.slip,
            {r.legLoad[0], r.legLoad[1]}, {r.injury.loss[kUpArmR], r.injury.loss[kUpArmL]}, r.alternates};
    return 1;
}

extern "C" int ragdoll_react(void* actor, int part, const float* point, const float dir[3],
    float speed, float damage, int weapon) {
    float at[3], radius;
    if (!game_reactions_ready() || !actor || actor == game_player() || !dir ||
        !(damage > 0) || part < 0 || part >= RAGDOLL_PARTS || !game_knock_target(actor, at, &radius))
        return 0;
    int slot = find(actor);
    if (slot >= 0 && !valid_owner(g_doll[slot])) {
        destroy(g_doll[slot]);
        slot = -1;
    }
    bool boss = game_boss(actor) != 0;
    bool flinch = boss && !config_boss_falls();
    if (boss && slot >= 0) {
        const Doll& d = g_doll[slot];
        // A blast can take over a bullet fall. Keep recovery from blasts
        // and contact protected even when bullets can topple a boss.
        if (flinch || (!d.reaction.active && (!d.reaction.bulletFall || d.rise.blast)))
            return 0;
    }
    if (slot < 0) {
        GameSkeleton skel;
        float placement[12];
        if (!game_skeleton(actor, &skel) || (flinch && boss_recovering(actor, skel)) ||
            !game_placement(skel.top, placement) ||
            !(Vec3(at[0] - placement[9], 0, at[2] - placement[11]).LengthSq() < 0.8f * 0.8f))
            return 0;
        for (int i : skel.part)
            if (i < 0)
                return 0;
        if (!spawn_doll(actor, 0, true, true))
            return 0;
        slot = find(actor);
        g_doll[slot].reaction.bossFlinch = flinch;
        balance_start(g_doll[slot]);
    }
    Doll& d = g_doll[slot];
    if (!d.down || !d.built || !valid_owner(d))
        return 0;
    Vec3 way = Vec3(dir[0], dir[1], dir[2]).NormalizedOr(Vec3::sZero());
    Reaction& r = d.reaction;
    if (!r.active) {
        if (d.support.protecting) {
            r.firing = 0;
            r.lastPart = part;
        }
        if (d.rise.ready && speed > 0) {
            // A glancing hit while pushing up need not restart the whole
            // fall. Let policy retain its impulse in case this hit kills.
            if (part != kHead && damage < 8.0f && speed <= 22.0f)
                return 0;
            // Return the rendered pose and velocities to these same bodies.
            // A subsequent death callback must not restore the rise again.
            release_brace(d);
            interrupt_rise(d);
            resume_fall(d);
        }
        apply_hit(d, {way * speed, 2.4f, part}, true);
        return 1;
    }
    r.sinceHit = r.blend = r.quiet = 0;
    r.lastPart = part;
    r.strength = speed;
    bool trunk = part == kTorso || part == kPelvis;
    bool leg = part >= kUpLegR;
    Vec3 hit = point ? Vec3(point[0], point[1], point[2]) : Vec3::sReplicate(FLT_MAX);
    // Sample the option on a hit so a pause menu change cannot cancel
    // a fall, and the next bullet can override an earlier short flinch.
    r.bossFlinch = flinch;
    if (flinch) {
        // Death can arrive before the first physics step. Preserve the
        // actual impact and shorten only the survivor's recovery.
        r.recover = 0.09f;
    } else {
        r.recover = max(r.recover, trunk ? (damage >= 8.0f ? 0.90f : 0.65f) : 0.38f);
        if (leg)
            r.foot[part >= kUpLegL].flinch = 0.43f;
        arm_wound(r.arms, d, part, hit, way, damage, weapon);
        injure_muscles(d, part, hit, damage);
    }
    // A surviving opponent can absorb part of the momentum through their
    // feet. Bound the total speed in this direction, including other pellets.
    reaction_com(d);
    float transfer = part == kTorso || part == kHead ? 0.38f : part == kPelvis ? 0.24f : leg ? 0.135f : 0.18f;
    if (trunk && speed > 22.0f) {
        // Bracing absorbs most of the extra shove from a heavy pistol.
        // A much larger impulse overwhelms that support progressively.
        float gain = 0.10f + 0.40f * smooth((speed - 52.0f) / 35.0f);
        transfer *= (22.0f + gain * (speed - 22.0f)) / speed;
    }
    float impulse = min(kPointKg[part] * max(0.0f, speed) * transfer,
                        max(0.0f, 2.85f - r.velocity.Dot(way)) * 76.0f);
    if (part == kHead && impulse > 0 && !way.IsNearZero()) {
        // A neck can only take a small relative kick. Apply it at the
        // head's centre of mass and distribute the remaining momentum at
        // a common velocity. A pelvis-only shove would fold the spine.
        BodyInterface& bi = g_world->GetBodyInterface();
        float ahead = (bi.GetLinearVelocity(d.body[kHead]) - r.velocity).Dot(way);
        float local = min(impulse, kMass[kHead] * Clamp(1.8f - ahead, 0.0f, 1.8f));
        float mass = 0;
        for (float m : kMass)
            mass += m;
        float shared = (impulse - local) / mass;
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            float share = shared * kMass[i] + (i == kHead ? local : 0.0f);
            if (share > 0)
                bi.AddImpulse(d.body[i], way * share);
        }
        r.kick += way * (local / 65.0f);
    } else if (impulse > 0 && !way.IsNearZero()) {
        BodyInterface& bi = g_world->GetBodyInterface();
        Vec3 center(bi.GetCenterOfMassPosition(d.body[part]));
        Vec3 lever = point ? hit - center : Vec3::sZero();
        lever = lever.LengthSq() < 0.7f * 0.7f ? lever * 0.55f : Vec3::sZero();
        float local = min(impulse, kMass[part] * kSnap[part]);
        bi.AddImpulse(d.body[part], way * local, RVec3(center + lever));
        if (impulse > local && trunk)
            bi.AddImpulse(d.body[kPelvis], way * (impulse - local));
        else
            impulse = local;
        r.kick += way * (impulse / 65.0f);
    }
    if (r.kick.LengthSq() > 4.0f)
        r.kick = r.kick.Normalized() * 2.0f;
    game_log("reaction hit %p part %d damage %.1f impulse %.2f steps %d", actor, part, damage, impulse, r.steps);
    return 1;
}
