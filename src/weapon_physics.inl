/* Part of ragdoll.cpp. Use the same Jolt clock, broad phase and level coordinates
   as the character solver, even when no character has fallen yet. */
namespace {
// A weak grip drives the existing drop, never an extra copy or a
// kinematic version of the character's hand.
struct DeathGrip {
    Doll* owner = nullptr;
    unsigned born = 0;
    int hand = -1;
    bool longGun = false, supporting = false;
    Vec3 local, expected;
    Quat turn;
};
struct LooseGun {
    BodyID body, level;
    Vec3 scan, path[kMaxSteps + 1], extent, launch, origin;
    float mass = 1;
    int steps = 0, scans = 0;
    bool separated = false, collect = false;
    void* droppedBy = nullptr;
    int id = 0;
    DeathGrip grip;
};
LooseGun guns[WEAPON_SLOTS];
int movingGuns, pendingGunMeshes, heldGuns;

bool gunDoorBlocked(Vec3Arg from, Vec3Arg way, Vec3Arg padding);

Vec3 gunVec(const float* v) {
    return Vec3(v[0], v[1], v[2]);
}
void gunStore(Vec3Arg v, float* a) {
    a[0] = v.GetX();
    a[1] = v.GetY();
    a[2] = v.GetZ();
}

bool gunLevel(LooseGun& gun, Vec3Arg at, int slot, const Shape* shape) {
    BodyCreationSettings s(shape, RVec3::sZero(), Quat::sIdentity(), EMotionType::Static,
        ObjectLayer(kGunLayers + 2 * slot));
    s.mUserData = kWeaponTag | slot;
    s.mFriction = 0.9f;
    BodyID id = g_world->GetBodyInterface().CreateAndAddBody(s, EActivation::DontActivate);
    if (id.IsInvalid())
        return false;
    drop_body(gun.level);
    gun.level = id;
    gun.scan = at;
    return true;
}

bool gunFloor(Vec3Arg at, Vec3Arg a, Vec3Arg b, Vec3Arg c) {
    Vec3 normal = (b - a).Cross(c - a);
    if (normal.GetY() <= 1.e-6f || normal.GetY() * normal.GetY() < .25f * normal.LengthSq())
        return false;
    const float tolerance = -.001f * normal.GetY();
    if ((b - a).Cross(at - a).GetY() < tolerance || (c - b).Cross(at - b).GetY() < tolerance ||
        (a - c).Cross(at - c).GetY() < tolerance)
        return false;
    float below = normal.Dot(at - a) / normal.GetY();
    return below >= -.05f && below <= 13.f;
}

bool gunMesh(LooseGun& gun, Vec3Arg at, int slot, void* owner = nullptr) {
    // DropOnDeath runs after the corpse acquired its floor, often between
    // views when just one room is populated. Share only the immutable shape.
    // A separate tagged body keeps its own reference after corpse cleanup.
    if (owner)
        for (const Doll& d : g_doll)
            if (d.live && d.character == owner && !d.level.IsInvalid() && d.level_shape &&
                (at - d.scan_at).LengthSq() < 9.f && floor_below(d, at + Vec3(0, .15f, 0), 12.f) >= 0 &&
                gunLevel(gun, at, slot, d.level_shape.GetPtr())) {
                game_log("weapon mesh %d shared floor owner %p", slot, owner);
                return true;
            }
    static float raw[kMaxTriangles * 9];
    float center[3];
    gunStore(at, center);
    int n = game_level_triangles(nullptr, nullptr, 0, center, kLevelReach, raw, kMaxTriangles);
    // At a doorway the first models may belong to another room. A nonempty
    // mesh alone is not proof that the floor below this particular gun exists.
    bool floor = false;
    for (int i = 0; i < n && !floor; ++i) {
        const float* p = raw + 9 * i;
        floor = gunFloor(at, gunVec(p), gunVec(p + 3), gunVec(p + 6));
    }
    if (!floor)
        return false;
    TriangleList tris;
    for (int i = 0; i < n; ++i) {
        const float* p = raw + 9 * i;
        if ((gunVec(p + 3) - gunVec(p)).Cross(gunVec(p + 6) - gunVec(p)).LengthSq() < 1.e-10f)
            continue;
        tris.push_back(Triangle(Float3(p[0], p[1], p[2]), Float3(p[3], p[4], p[5]), Float3(p[6], p[7], p[8])));
    }
    if (tris.empty())
        return false;
    MeshShapeSettings mesh(tris);
    mesh.SetEmbedded();
    auto shape = mesh.Create();
    if (shape.HasError() || !gunLevel(gun, at, slot, shape.Get().GetPtr()))
        return false;
    game_log("weapon mesh %d triangles %d at %.2f %.2f %.2f", slot, n, at.GetX(), at.GetY(), at.GetZ());
    return true;
}

bool gunBlocked(const LooseGun& gun, Vec3Arg a, Vec3Arg b) {
    if ((a - b).LengthSq() < 1.e-8f)
        return false;
    RayCastResult hit;
    return level_for_cast(gun.level).CastRay(RRayCast(RVec3(a), b - a), hit) &&
           hit.mFraction < 0.999f;
}

// Slab intersection with the weapon in its own frame. Keep the actual first
// contact for torque, rather than a fixed push applied to its centre.
float gunIntersection(Vec3Arg p, Vec3Arg v, Vec3Arg half, float range = 1) {
    float lo = 0, hi = range;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(v[i]) < 1.e-6f) {
            if (std::abs(p[i]) > half[i])
                return -1;
            continue;
        }
        float a = (-half[i] - p[i]) / v[i], b = (half[i] - p[i]) / v[i];
        lo = max(lo, min(a, b));
        hi = min(hi, max(a, b));
        if (lo > hi)
            return -1;
    }
    return lo;
}

constexpr float kGripTime = .34f;
int gripBit(int hand) { return hand == kHandR ? 1 : 2; }

void letGo(LooseGun& gun, const char* reason) {
    DeathGrip& grip = gun.grip;
    if (!grip.owner)
        return;
    Doll& d = *grip.owner;
    if (d.born == grip.born) {
        d.reaction.fatalArms &= ~gripBit(grip.hand);
        game_log("weapon release %d hand %d after %.3f s: %s", int(&gun - guns), grip.hand,
            d.age - d.reaction.deathAge, reason);
    }
    // Nothing changes the item's velocity or its swept path on release.
    grip.owner = nullptr;
    --heldGuns;
}

float gripPower(const Doll& d, int hand) {
    const Reaction& r = d.reaction;
    if (!(r.fatalArms & gripBit(hand)) || r.injury.loss[hand] >= .12f ||
        (d.support.hand == hand && d.support.palm))
        return 0;
    float strength = max(0.f, 1.f - r.injury.loss[hand - 1] * 1.15f - r.injury.loss[hand - 2] * .68f);
    float remaining = kGripTime * strength - (d.age - r.deathAge);
    return strength * r.fatalPower * smooth(remaining / .11f);
}

bool foreEndHeld(const Doll& d, Mat44Arg m) {
    const Reaction& r = d.reaction;
    if (d.body[kHandL].IsInvalid() || d.support.hand == kHandL ||
        (r.arms.hand == kHandL && r.arms.weight > .05f) || r.injury.loss[kHandL] >= .12f ||
        r.injury.loss[kLoArmL] >= .30f || r.injury.loss[kUpArmL] >= .35f)
        return false;
    Vec3 p = m.InversedRotationTranslation() * part_position(d, kHandL);
    return (p - Vec3(0, 0, Clamp(p.GetZ(), .11f, .52f))).LengthSq() < Square(.14f);
}

Vec3 limitGrip(Vec3Arg v, float maximum) {
    return v.LengthSq() > Square(maximum) ? v * (maximum / v.Length()) : v;
}
} // namespace

extern "C" int weapon_gripped(int slot) {
    return unsigned(slot) < WEAPON_SLOTS && guns[slot].grip.owner != nullptr;
}

extern "C" void weapon_release(int slot) {
    if (unsigned(slot) < WEAPON_SLOTS)
        letGo(guns[slot], "pickup");
}

extern "C" void weapon_release_grips() {
    if (heldGuns)
        for (auto& gun : guns)
            letGo(gun, "disabled");
}

extern "C" void weapon_forget_owner(void* owner) {
    if (!movingGuns)
        return;
    for (auto& gun : guns) {
        if (gun.droppedBy == owner)
            gun.droppedBy = nullptr;
        if (gun.grip.owner && gun.grip.owner->character == owner)
            letGo(gun, "owner gone");
    }
}

extern "C" int weapon_grip(int slot, void* owner, int held, int side) {
    if (!config_hold_weapon_on_death() || unsigned(slot) >= WEAPON_SLOTS || !owner ||
        unsigned(side) > 1 || (side && held == weapon_single(held)) ||
        !(one_handed(weapon_single(held)) || long_gun(held)))
        return 0;
    LooseGun& gun = guns[slot];
    if (gun.body.IsInvalid() || gun.droppedBy != owner || gun.id != weapon_single(held))
        return 0;
    gun.droppedBy = nullptr;
    int index = find(owner);
    if (index < 0)
        return 0;
    Doll& d = g_doll[index];
    int hand = side ? kHandL : kHandR;
    if (d.down || !d.built || d.body[hand].IsInvalid() || d.reaction.fatalHeld != held ||
        !game_skeleton_matches(owner, &d.skel))
        return 0;
    for (const auto& other : guns)
        if (other.grip.owner == &d && other.grip.hand == hand)
            return 0;
    Mat44 wrist = body_matrix(d.body[hand]), model = body_matrix(gun.body);
    Vec3 local = wrist.InversedRotationTranslation() * model.GetTranslation();
    float elapsed = d.age - d.reaction.deathAge;
    float power = gripPower(d, hand);
    // A native drop can arrive between views. If its floor is not ready,
    // retain the normal delayed launch instead of issuing a second push.
    bool attach = !gun.level.IsInvalid() && elapsed >= 0 && elapsed <= .18f &&
        power > .15f && local.LengthSq() < Square(.23f);
    game_log("weapon grip %d id %d hand %d t %.3f gap %.3f power %.2f attached %d",
        slot, held, hand, elapsed, local.Length(), power, attach);
    if (!attach) {
        d.reaction.fatalArms &= ~gripBit(hand);
        return 0;
    }
    DeathGrip& grip = gun.grip;
    grip.owner = &d;
    grip.born = d.born;
    grip.hand = hand;
    grip.longGun = long_gun(held);
    grip.supporting = grip.longGun && foreEndHeld(d, model);
    grip.local = limitGrip(local, .11f);
    grip.turn = wrist.GetQuaternion().Conjugated() * model.GetQuaternion();
    ++heldGuns;
    // The game's ejection velocity is for a loose gun. Start a retained
    // one at the hand's velocity, without pulling its position backwards.
    BodyInterface& bi = g_world->GetBodyInterface();
    grip.expected = bi.GetPointVelocity(d.body[hand], RVec3(wrist * grip.local));
    bi.SetLinearAndAngularVelocity(gun.body, grip.expected, bi.GetAngularVelocity(d.body[hand]));
    return 1;
}

extern "C" void weapon_grip_step() {
    if (!heldGuns)
        return;
    BodyInterface& bi = g_world->GetBodyInterface();
    for (auto& gun : guns) {
        DeathGrip& grip = gun.grip;
        if (!grip.owner)
            continue;
        Doll& d = *grip.owner;
        float power = gripPower(d, grip.hand);
        if (!d.live || d.born != grip.born || d.down || power < .075f) {
            letGo(gun, "relaxed");
            continue;
        }
        BodyID hand = d.body[grip.hand];
        Mat44 wrist = body_matrix(hand), item = body_matrix(gun.body);
        Vec3 point = wrist * grip.local;
        Vec3 gap = point - item.GetTranslation();
        Vec3 velocity = bi.GetLinearVelocity(gun.body);
        Vec3 relative = bi.GetPointVelocity(hand, RVec3(point)) - velocity;
        if (gap.LengthSq() > Square(.135f) || relative.LengthSq() > Square(5.5f)) {
            letGo(gun, "separated");
            continue;
        }
        // A damped spring at the wrist. Limit the load on the small hand
        // body, without turning a weapon impact into a second death impulse.
        Vec3 gravity = g_world->GetGravity();
        Vec3 force = (gap * 1080.f + relative * 44.f - gravity) * gun.mass;
        force = limitGrip(force, 96.f * power);
        bi.AddForce(gun.body, force);
        bi.AddForce(hand, -limitGrip(force, 8.f * power));
        grip.expected = velocity + (gravity + force / gun.mass) * kStep;

        // The drop's origin is the grip. Once the left palm leaves the
        // fore-end, the weight of the barrel turns the gun about that grip.
        if (grip.supporting && !foreEndHeld(d, item))
            grip.supporting = false;
        bool hanging = grip.longGun && !grip.supporting;
        Quat target = wrist.GetQuaternion() * grip.turn;
        Vec3 turn = (target * item.GetQuaternion().Conjugated()).GetAngularVelocity(1.f);
        Vec3 spin = bi.GetAngularVelocity(gun.body);
        Vec3 rate = bi.GetAngularVelocity(hand) - spin;
        Vec3 change = hanging ? item.GetAxisZ().Cross(gravity) * 2.5f - spin * 3.f :
            (turn * 300.f + rate * 28.f) * power;
        bi.SetAngularVelocity(gun.body, spin + limitGrip(change, 90.f) * kStep);
    }
}

extern "C" void weapon_retire(int slot) {
    LooseGun& gun = guns[slot];
    letGo(gun, "removed");
    gun.droppedBy = nullptr;
    if (gun.collect) {
        gun.collect = false;
        --pendingGunMeshes;
    }
    if (!gun.body.IsInvalid())
        --movingGuns;
    drop_body(gun.body);
}

extern "C" void weapon_remove(int slot) {
    LooseGun& gun = guns[slot];
    weapon_retire(slot);
    drop_body(gun.level);
    gun.separated = false;
    gun.steps = 0;
}

extern "C" void weapon_reset() {
    for (int i = 0; i < WEAPON_SLOTS; ++i)
        weapon_remove(i);
}

static int spawn_item(int slot, int id, const float pose[12], const float velocity[3], void* fallen_owner) {
    if (unsigned(slot) >= WEAPON_SLOTS || id < 1 || id > 15)
        return 0;
    ensure_world();
    g_world->SetGravity(Vec3(0, -kGravity * config_gravity(), 0));
    LooseGun& gun = guns[slot];
    if (!gun.body.IsInvalid())
        return 0;
    Mat44 m = load(pose);
    Vec3 at = m.GetTranslation();
    // The engine empties its draw list between frames. A drop often occurs
    // then. Keep the projectile at the hand until the first populated view.
    gun.scan = at;
    gun.launch = gunVec(velocity);
    gun.droppedBy = fallen_owner;
    gun.id = id;
    gun.origin = at;
    gun.separated = false;
    gun.scans = 0;
    bool ready = gunMesh(gun, at, slot, fallen_owner);
    const bool longGun = id <= 2 || id == 7 || id == 10 || id == 11 || id >= 14;
    const bool compact = id == 8 || id == 6;
    gun.extent = longGun   ? Vec3(.039f, .075f, .42f)
                 : compact ? Vec3(.039f, .087f, .21f)
                           : Vec3(.034f, .064f, .113f);
    BodyCreationSettings s(new BoxShape(gun.extent, .016f), RVec3(at), rotation_of(m), EMotionType::Dynamic,
        ObjectLayer(kGunLayers + 2 * slot + 1));
    s.mMotionQuality = EMotionQuality::LinearCast;
    s.mUserData = kWeaponTag | slot;
    s.mFriction = .76f;
    s.mRestitution = .32f;
    s.mAngularDamping = .38f;
    s.mMaxAngularVelocity = 35;
    s.mMaxLinearVelocity = 36;
    s.mOverrideMassProperties = EOverrideMassProperties::CalculateInertia;
    gun.mass = longGun ? 3.4f : compact ? 1.65f : .91f;
    s.mMassPropertiesOverride.mMass = gun.mass;
    s.mLinearVelocity = gunVec(velocity);
    s.mAngularVelocity = Vec3(4, 2, -2) + s.mLinearVelocity.Cross(Vec3::sAxisY());
    gun.body =
        g_world->GetBodyInterface().CreateAndAddBody(s, ready ? EActivation::Activate : EActivation::DontActivate);
    if (gun.body.IsInvalid()) {
        weapon_remove(slot);
        return 0;
    }
    if (!ready) {
        gun.collect = true;
        ++pendingGunMeshes;
        game_log("weapon awaiting scene %d at %.2f %.2f %.2f", slot, at.GetX(), at.GetY(), at.GetZ());
    }
    ++movingGuns;
    gun.path[0] = at;
    return 1;
}

extern "C" int weapon_spawn(int slot, int id, const float pose[12], const float velocity[3], void* fallen_owner) {
    return config_weapon_physics() && spawn_item(slot, id, pose, velocity, fallen_owner);
}

extern "C" int weapon_return_carried(int slot, int id, const float pose[12], const float velocity[3]) {
    return spawn_item(slot, id, pose, velocity, nullptr);
}

extern "C" void weapon_collect_level() {
    if (!pendingGunMeshes)
        return;
    for (int i = 0; i < WEAPON_SLOTS; ++i) {
        auto& gun = guns[i];
        if (!gun.collect)
            continue;
        // Try again as the view fills in, without scanning the entire scene
        // for every single model in a crowded room.
        int scan = gun.scans++;
        if (scan && (scan & (scan - 1)))
            continue;
        bool launch = gun.level.IsInvalid();
        if (!gunMesh(gun, gun.path[gun.steps], i))
            continue;
        gun.collect = false;
        --pendingGunMeshes;
        if (launch) {
            BodyInterface& bi = g_world->GetBodyInterface();
            bi.SetLinearAndAngularVelocity(gun.body, gun.launch, Vec3(4, 2, -2) + gun.launch.Cross(Vec3::sAxisY()));
            bi.ActivateBody(gun.body);
        }
    }
}

extern "C" void weapon_start_frame() {
    if (!movingGuns)
        return;
    for (int i = 0; i < WEAPON_SLOTS; ++i) {
        auto& gun = guns[i];
        if (gun.body.IsInvalid())
            continue;
        gun.scans = 0;
        gun.path[0] = gun.path[gun.steps];
        gun.steps = 0;
        if (!gun.collect && (gun.path[0] - gun.scan).LengthSq() > 25) {
            gun.collect = true;
            ++pendingGunMeshes;
        }
    }
}

extern "C" void weapon_sample_step() {
    if (!movingGuns)
        return;
    for (auto& gun : guns) {
        if (!gun.body.IsInvalid() && gun.steps < kMaxSteps) {
            const Body* item = read_part(gun.body);
            if (!item)
                continue;
            Vec3 position(item->GetPosition());
            if (gun.grip.owner && (item->GetLinearVelocity() - gun.grip.expected).LengthSq() > Square(1.05f))
                letGo(gun, "collision");
            gun.path[++gun.steps] = position;
        }
    }
}

extern "C" int weapon_pose(int slot, float pose[12]) {
    auto& gun = guns[slot];
    if (gun.body.IsInvalid())
        return 0;
    store(body_matrix(gun.body), pose);
    return 1;
}

extern "C" int weapon_supported(int slot) {
    return !guns[slot].level.IsInvalid();
}

extern "C" int weapon_grounded(int slot) {
    const LooseGun& g = guns[slot];
    if (g.grip.owner || g.level.IsInvalid() || g.body.IsInvalid() ||
        g_world->GetBodyInterface().GetLinearVelocity(g.body).LengthSq() > 1.f)
        return 0;
    Vec3 p = g.path[g.steps];
    return gunBlocked(g, p + Vec3(0, .04f, 0), p - Vec3(0, .19f, 0));
}

// Other enemies can claim a gun on the ground only across a clear walkable
// stretch. Reject shortcuts through walls, across gaps or between storeys.
extern "C" int weapon_accessible(int slot, const float start[3]) {
    const LooseGun& g = guns[slot];
    if (g.level.IsInvalid() || g.body.IsInvalid())
        return 0;
    Vec3 feet = gunVec(start), p = g.path[g.steps], delta = p - feet;
    if (std::abs(delta.GetY()) > .55f || delta.LengthSq() > 64.f ||
        gunBlocked(g, feet + Vec3(0, .88f, 0), p + Vec3(0, .045f, 0)) ||
        gunBlocked(g, feet + Vec3(0, .35f, 0), p + Vec3(0, .35f, 0)))
        return 0;
    int n = int(delta.Length() / .4f);
    for (int k = 1; k < n; ++k) {
        Vec3 at = feet + delta * (float(k) / n);
        if (!gunBlocked(g, at + Vec3(0, .25f, 0), at - Vec3(0, .32f, 0)))
            return 0;
    }
    return 1;
}

extern "C" int weapon_hand(const float from[3], const float dir[3], const float right[3], const float left[3]) {
    Vec3 p = gunVec(from), d = gunVec(dir).NormalizedOr(Vec3::sZero());
    float best = 1.e20f, miss = 1.e20f;
    int side = 0;
    for (int i = 0; i < 2; ++i) {
        Vec3 delta = gunVec(i ? left : right) - p;
        float t = d.Dot(delta), r2 = (delta - d * t).LengthSq();
        if (t < -.13f)
            continue;
        if (r2 <= .13f * .13f) {
            float entry = t - std::sqrt(.13f * .13f - r2);
            if (entry < best) {
                best = entry;
                side = i;
            }
        } else if (best == 1.e20f && r2 < miss) {
            miss = r2;
            side = i;
        }
    }
    return side;
}

extern "C" float weapon_held(int id, const float mount[12], const float from[3], const float dir[3], float range) {
    if (range <= 0 || id < 3 || id > 15)
        return -1;
    // The attachment is at the grip. The barrel extends along its local Z.
    // Include a few cm for the difference between rendering and bullet ticks.
    Mat44 inv = load(mount).InversedRotationTranslation();
    Vec3 p = inv * gunVec(from), d = inv.Multiply3x3(gunVec(dir));
    bool longGun = id == 7 || id == 10 || id == 11 || id >= 14;
    float length = longGun ? .63f : id == 6 ? .39f : id == 8 ? .29f : .21f;
    float grip = gunIntersection(p, d, Vec3(.088f, .117f, .094f), range);
    float barrel =
        gunIntersection(p - Vec3(0, .055f, length * .5f), d, Vec3(.082f, .079f, length * .5f + .035f), range);
    return grip < 0 ? barrel : barrel < 0 ? grip : min(grip, barrel);
}

extern "C" int weapon_strike(const float from[3], const float to[3], float impulse) {
    if (!movingGuns || impulse <= 0)
        return -1;
    Vec3 p = gunVec(from), d = gunVec(to) - p;
    if (d.LengthSq() < 1.e-10f)
        return -1;
    int slot = -1;
    float first = 2;
    for (int i = 0; i < WEAPON_SLOTS; ++i) {
        auto& gun = guns[i];
        if (gun.body.IsInvalid() || gun.level.IsInvalid())
            continue;
        Mat44 inv = body_matrix(gun.body).InversedRotationTranslation();
        float t = gunIntersection(inv * p, inv.Multiply3x3(d), gun.extent + Vec3::sReplicate(.046f));
        if (t < 0 || t >= first || gunBlocked(gun, p, p + d * t))
            continue;
        first = t;
        slot = i;
    }
    if (slot >= 0) {
        LooseGun& gun = guns[slot];
        letGo(gun, "struck");
        BodyInterface& bi = g_world->GetBodyInterface();
        Vec3 at = Vec3(bi.GetPosition(gun.body)), direction = d.Normalized();
        // A downward shot on a supported gun used to spend nearly the entire
        // impulse pressing it into the floor. Redirect part of it on rebound.
        if (direction.GetY() < .15f && gunBlocked(gun, at, at - Vec3(0, .18f, 0))) {
            Vec3 sideways = direction * Vec3(1, 0, 1);
            direction = sideways.NormalizedOr(Vec3::sZero()) * .85f + Vec3(0, .42f, 0);
        }
        float strength = impulse * std::sqrt(gun.mass);
        Vec3 contact = at + (p + d * first - at) * .55f;
        bi.AddImpulse(gun.body, direction * strength, RVec3(contact));
    }
    return slot;
}

extern "C" float weapon_reach(int slot, int owner, const float before[3], const float now[3]) {
    LooseGun& g = guns[slot];
    if (g.body.IsInvalid() || g.level.IsInvalid())
        return 2;
    Vec3 a = gunVec(before), v = gunVec(now) - a;
    if (v.LengthSq() > 4)
        return 2;
    int n = max(1, g.steps);
    for (int i = 0; i < n; ++i) {
        Vec3 p = g.path[i], w = g.path[min(i + 1, g.steps)] - p;
        // A vertical capsule reaches from a gun on the floor to either hand.
        Vec3 base = a + v * (float(i) / n), rel = p - base, speed = w - v / float(n);
        float y = min(1.35f, max(.18f, rel.GetY()));
        Vec3 start = rel - Vec3(0, y, 0);
        const float r = .75f;
        if (owner && !g.separated) {
            // An extended arm can start just OUTSIDE the catch capsule.
            // Require travel away from the original grip as well as a clear
            // exit, so the first inward step is never counted as a rebound.
            if (start.LengthSq() > (r + .04f) * (r + .04f) && (p - g.origin).LengthSq() > .25f * .25f)
                g.separated = true;
            else if (rel.GetY() > .20f || g_world->GetBodyInterface().GetLinearVelocity(g.body).LengthSq() > .25f ||
                     !gunBlocked(g, p, p - Vec3(0, .22f, 0)))
                continue;
        }
        float t = 0, c = start.LengthSq() - r * r;
        if (c > 0) {
            float b = start.Dot(speed), l = speed.LengthSq(), det = b * b - l * c;
            if (b >= 0 || det < 0 || l < 1.e-10f)
                continue;
            t = (-b - std::sqrt(det)) / l;
            if (t > 1)
                continue;
        }
        Vec3 point = p + w * t, reach = base + v * (t / n);
        Vec3 chest = reach + Vec3(0, .88f, 0);
        if (!gunBlocked(g, chest, point) && !gunDoorBlocked(chest, point - chest, Vec3::sZero()))
            return (i + t) / n;
    }
    return 2;
}

// Local steering only. Never move through a wall, over a drop or across a
// level portal. Prefer a reachable spot that breaks the player's sightline.
extern "C" int weapon_route(int slot, const float start[3], const float threat[3], int retreat, float step[3]) {
    auto& g = guns[slot];
    if (g.level.IsInvalid() || (!retreat && g.body.IsInvalid()))
        return 0;
    Vec3 feet = gunVec(start), at = feet + Vec3(0, .92f, 0), eye = gunVec(threat) + Vec3(0, 1.4f, 0);
    Vec3 target = g.path[g.steps];
    if (retreat && gunBlocked(g, eye, at))
        return 0;
    Vec3 wish = (retreat ? at - eye : target - at) * Vec3(1, 0, 1);
    if (wish.LengthSq() < .01f)
        return 0;
    wish = wish.Normalized();
    float best = -100;
    for (int j = 0; j < 9; ++j) {
        float angle = (j % 2 ? 1.f : -1.f) * ((j + 1) / 2) * .40f;
        Vec3 dir = Quat::sRotation(Vec3::sAxisY(), angle) * wish;
        Vec3 side = dir.Cross(Vec3::sAxisY()) * .24f;
        bool clear = true;
        for (int k = -1; k <= 1; ++k) {
            Vec3 p = at + side * float(k);
            if (gunBlocked(g, p, p + dir * .55f) ||
                gunBlocked(g, p - Vec3(0, .67f, 0), p - Vec3(0, .67f, 0) + dir * .55f))
                clear = false;
        }
        if (!clear || gunDoorBlocked(at, dir * .14f, Vec3(.24f, .67f, .24f)) ||
            !gunBlocked(g, feet + dir * .35f + Vec3(0, .22f, 0), feet + dir * .35f - Vec3(0, .25f, 0)))
            continue;
        float score = dir.Dot(wish) + (retreat && gunBlocked(g, eye, at + dir * 1.6f) ? 2.f : 0.f);
        if (score > best) {
            best = score;
            gunStore(dir, step);
            if (!retreat)
                return 1; // Directions are already ordered by increasing deviation.
        }
    }
    return best > -1;
}
