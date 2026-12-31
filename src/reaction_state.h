// The same bodies can finish a step after death without controlling the NPC.
struct ReactionFoot {
    Quat flat = Quat::sIdentity();
    Vec3 ankle = Vec3::sZero();
    Vec3 contact = Vec3::sZero();
    Vec3 from = Vec3::sZero(), to = Vec3::sZero();
    float upper = 0, lower = 0, height = 0;
    float supportTime = 0;
    float flinch = 0;
    float slope = 0;
    float yaw = 0;
    bool lifted = false;
    int samples = 0;
};

struct MuscleInjury {
    float loss[RAGDOLL_PARTS] = {};
    static constexpr float limit = 0.45f;
    static constexpr float recovery = 0.1f; // fraction of normal torque per game second

    void heal(float seconds) {
        for (float& amount : loss)
            amount = max(0.0f, amount - seconds * recovery);
    }

    float leg(int side) const {
        int thigh = side ? kUpLegL : kUpLegR;
        return max(loss[thigh], max(loss[thigh + 1], loss[thigh + 2]));
    }
};

struct Reaction {
    ReactionArms arms;
    ReactionFoot foot[2];
    MuscleInjury injury;
    float legLoad[2] = {};
    bool active = false, bossFlinch = false, bulletFall = false;
    int contacts = 0, moving = -1, steps = 0, alternates = 0;
    int firing = 0, lastPart = -1;
    float stride = 0, period = 0, unsupported = 0;
    float quiet = 0, slip = 0, blend = 0, sinceHit = 0;
    float recover = 0;
    float nextTrace = 0;
    int tracedFire = 0, tracedSteps = 0;
    float fatalTime = 0, fade = 0, strength = 0;
    // Grips and the final balance response are independent settings.
    // An opened hand cannot take the same weapon back on a later frame.
    int fatalHeld = 0, fatalArms = 0;
    float deathAge = 0, fatalPower = 0;
    bool fatalMotion = false, catchStep = false;
    float height = 0, stanceHeight = 0, lastStep = -1;
    Vec3 aim = Vec3::sZero(), kick = Vec3::sZero();
    Vec3 right = Vec3::sAxisX(), forward = Vec3::sAxisZ();
    Vec3 center = Vec3::sZero(), velocity = Vec3::sZero();
    Vec3 hipOffset = Vec3::sZero();
    const void* doorKey = nullptr;
    bool doorFall = false;
    Vec3 doorStart = Vec3::sZero();
    Vec3 doorOut = Vec3::sZero();
    uint32 doorOverlap = 0;
    Quat rest[RAGDOLL_PARTS];
};

constexpr float kAnkleHeight = 0.084f;

// A capsule rolls onto its side even in quiet stance. Use a short rounded
// sole with a heel behind the ankle and a toe in front. Account for the
// toe-down orientation of the animated foot at takeover.
RefConst<Shape> reaction_sole(Reaction& r, int part, Vec3Arg ankle, Vec3Arg toe,
                              Mat44Arg inverse, Vec3Arg forward, Vec3Arg right) {
    ReactionFoot& f = r.foot[part == kFootL];
    Vec3 up = Vec3::sAxisY();
    Vec3 side(right.GetX(), 0, right.GetZ());
    side = side.NormalizedOr(Vec3::sAxisX());
    Vec3 ahead = side.Cross(up);
    Vec3 line = (toe - ankle).NormalizedOr(forward);
    float pitch = Clamp(ATan2(-line.GetY(), line.Dot(ahead)) - 0.37f, -0.75f, 1.15f);
    Quat turn = Quat::sRotation(side, pitch);
    f.flat = turn.Conjugated() * inverse.GetQuaternion().Conjugated();
    Vec3 offset = turn * (ahead * 0.052f - up * (kAnkleHeight - 0.037f));
    Quat box = inverse.GetQuaternion() * turn * Mat44(Vec4(side, 0), Vec4(up, 0), Vec4(ahead, 0), Vec4(0, 0, 0, 1)).GetQuaternion();
    RefConst<Shape> sole = new BoxShape(Vec3(0.055f, 0.037f, 0.122f), 0.016f);
    RotatedTranslatedShapeSettings settings(inverse * (ankle + offset), box.Normalized(), sole.GetPtr());
    settings.SetEmbedded();
    return settings.Create().Get();
}
